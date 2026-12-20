#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// The level top of a fluid, from above and from below. Its material's values are in
// docs/physics/fluid-volumes.md, "How it looks".

#include "mesh_view.glsli"
#include "shadow_sampling.glsli"
#include "probe_sampling.glsli"
#include "mesh_material.glsli"
#include "lighting.glsli"
#include "scene_behind.glsli"
#include "fluid_light.glsli"
#include "fluid_ripples.glsli"

layout(location = 0) out vec4 outColor;

// Water's, against air.
const float REFRACTIVE_INDEX = 1.33;
const float FACING_REFLECTANCE = 0.02;

// The second layer of ripples: smaller, slower and the other way, so neither is seen to repeat.
const float SECOND_LAYER_SCALE = 2.7;
const vec2 FIRST_DRIFT = vec2(0.83, 0.56);
const vec2 SECOND_DRIFT = vec2(-0.47, 0.36);

// How far down a shadow on it is read, so its ripples break the shadow's edge.
const float SHADOW_METRES = 0.3;

// The slopes over which a ring breaks into foam.
const float BREAKS_FROM = 0.35;
const float BREAKS_BY = 0.9;

float RippleMetres()   { return max(pushData.Params[0].x, 1e-3); }
float RippleSpeed()    { return pushData.Params[0].y; }
float ClearMetres()    { return max(pushData.Params[0].z, 1e-3); }
float FoamMetres()     { return max(pushData.Params[0].w, 1e-3); }
float FoamStrength()   { return pushData.Params[1].x; }
float Bending()        { return pushData.Params[1].y; }

vec2 RippleSlope(vec2 uv)
{
    return texture(BindlessTextures[pushData.NormalTextureIndex], uv).xy * 2.0 - 1.0;
}

// Two directions along a surface that faces `up`: world x and z when it is level.
struct SurfaceAxes
{
    vec3 U;
    vec3 V;
};

SurfaceAxes AxesOf(vec3 up)
{
    vec3 across = vec3(up.y, -up.x, 0.0);
    vec3 u = dot(across, across) > 1e-4 ? normalize(across) : vec3(1.0, 0.0, 0.0);
    return SurfaceAxes(u, cross(u, up));
}

// How the material's ripples lean the surface. Placed by world position, so a pool's faces join.
vec2 DriftingSlope(SurfaceAxes axes)
{
    if (pushData.NormalTextureIndex == 0xFFFFFFFFu)
        return vec2(0.0);
    vec2 at = vec2(dot(inWorldPos, axes.U), dot(inWorldPos, axes.V)) / RippleMetres();
    float drift = frame.ViewPositionTime.w * RippleSpeed() / RippleMetres();
    return RippleSlope(at + FIRST_DRIFT * drift) + RippleSlope(at.yx * SECOND_LAYER_SCALE + SECOND_DRIFT * drift);
}

float SchlickReflectance(float cosine)
{
    float grazing = 1.0 - clamp(cosine, 0.0, 1.0);
    float squared = grazing * grazing;
    return FACING_REFLECTANCE + (1.0 - FACING_REFLECTANCE) * squared * squared * grazing;
}

// From below, light past the critical angle is all turned back: the window overhead is round.
float ReflectanceFromBelow(float cosine)
{
    float sineSquared = REFRACTIVE_INDEX * REFRACTIVE_INDEX * (1.0 - cosine * cosine);
    return sineSquared >= 1.0 ? 1.0 : SchlickReflectance(sqrt(1.0 - sineSquared));
}

// What is seen through the surface at this pixel, against what lies straight behind it.
struct SeenThrough
{
    float Metres; // of fluid, or of air from below, to what is seen
    vec3 Change;  // of the scene's colour
};

// A surface leant by a small angle turns the light through it by a fixed part of that angle, so what
// is seen moves by how far off it is: nothing at a shore, and more the deeper it lies.
SeenThrough SeeThrough(vec3 lean, vec3 toEye, bool above)
{
    SeenThrough straight = SeenThrough(MetresToSceneBehind(), vec3(0.0));
    if (!HasSceneColor() || Bending() <= 0.0)
        return straight;
    float turned = above ? 1.0 - 1.0 / REFRACTIVE_INDEX : REFRACTIVE_INDEX - 1.0;
    vec3 seen = inWorldPos - (toEye + lean * turned * Bending()) * straight.Metres;
    vec2 pixel = ScenePixelOf(seen);
    float metres = MetresToSceneAt(pixel);
    // Something in front of the surface is drawn there, and is not seen through it.
    if (metres <= 0.0)
        return straight;
    return SeenThrough(metres, SceneColorAt(pixel) - SceneColorAt(gl_FragCoord.xy));
}

vec3 AmbientToward(vec3 direction)
{
    vec3 sky = mix(frame.AmbientGround.rgb, frame.AmbientSky.rgb, 0.5 + 0.5 * direction.y);
    return max(SampleProbeAmbient(inWorldPos, direction, sky), vec3(max(frame.MinAmbient, 0.0)));
}

struct SurfaceLight
{
    vec3 Diffuse;
    vec3 Highlight;
};

// `toEye` is on the surface's upper side, where the lights are.
SurfaceLight LightFromAbove(vec3 up, vec3 rippled, vec3 toEye)
{
    float exponent = exp2(mix(11.0, 1.0, clamp(pushData.RoughnessFactor, 0.0, 1.0)));
    SurfaceLight result = SurfaceLight(AmbientToward(up), vec3(0.0));
    vec3 shadowed = inWorldPos + (rippled - up * dot(rippled, up)) * SHADOW_METRES;
    uint count = min(frame.LightCount, MAX_LIGHTS);
    for (uint i = 0u; i < count; ++i)
    {
        GpuLight light = frame.Lights[i];
        CONTINUE_UNLESS_LIGHT_LIVE(light, false);
        CONTINUE_UNLESS_LIGHT_IN_RANGE(light, inWorldPos)
        float visibility = ResolveSingleShadowVisibility(light, shadowed, up);
        DirectLightTerms terms =
            EvaluateDirectLight(light, inWorldPos, rippled, toEye, 0.0, exponent, visibility);
        result.Diffuse += terms.Diffuse * terms.Radiance;
        result.Highlight += terms.Diffuse * terms.Specular * terms.Radiance;
    }
    return result;
}

// Where what stands behind it comes within the foam's depth of the surface, with a ragged edge.
float FoamAt(float metresDown, vec2 slope)
{
    float edge = FoamMetres() * (1.0 + 0.5 * slope.x);
    return clamp(FoamStrength() * (1.0 - smoothstep(0.0, edge, metresDown)), 0.0, 1.0);
}

// Where a ring stands steep enough to break.
float FoamOfRipples(vec3 lean)
{
    return clamp(FoamStrength() * smoothstep(BREAKS_FROM, BREAKS_BY, length(lean)), 0.0, 1.0);
}

void main()
{
    vec3 up = normalize(inWorldNormal);
    SurfaceAxes axes = AxesOf(up);
    vec2 slope = DriftingSlope(axes);
    vec3 drifting = (axes.U * slope.x + axes.V * slope.y) * pushData.NormalScale;
    vec3 rings = LeanOfRipples(inWorldPos);
    vec3 rippled = normalize(up + drifting + rings);
    vec3 toEye = normalize(frame.ViewPositionTime.xyz - inWorldPos);
    bool above = gl_FrontFacing;

    // All that needs no light comes first, so that little is held through the loop over the lights:
    // docs/renderer/material-shaders.md, "What is held through the lights".
    SeenThrough behind = SeeThrough(rippled - up * dot(rippled, up), toEye, above);
    // Seen from below, what is behind the surface is air.
    float hidden = above ? pushData.BaseColor.a * (1.0 - exp(-behind.Metres / ClearMetres())) : 0.0;
    float foam = above ? max(FoamAt(MetresToSceneBehind() * dot(toEye, up), slope), FoamOfRipples(rings)) : 0.0;

    // Seen from below, a light shines through to the eye where it would glint above to its mirror image.
    vec3 toEyeAbove = above ? toEye : reflect(toEye, up);
    toEyeAbove = normalize(toEyeAbove + up * max(1e-3 - dot(toEyeAbove, up), 0.0));
    float cosine = clamp(dot(rippled, toEyeAbove), 0.0, 1.0);
    float reflected = above ? SchlickReflectance(cosine) : ReflectanceFromBelow(cosine);
    float coverage = 1.0 - (1.0 - hidden) * (1.0 - reflected);

    SurfaceLight light = LightFromAbove(up, rippled, toEyeAbove);
    vec3 fluid = pushData.BaseColor.rgb * light.Diffuse;
    vec3 mirrorward = reflect(-toEye, rippled);
    vec3 mirrored = above ? AmbientToward(mirrorward) : fluid * FluidLightToward(dot(mirrorward, up));

    vec3 colour = fluid * hidden * (1.0 - reflected) + mirrored * reflected + light.Highlight;
    // Blending leaves this much of what is straight behind, blended surfaces there included, so what is
    // seen instead goes on as the difference.
    colour += behind.Change * (1.0 - coverage);
    colour = mix(colour, light.Diffuse, foam);
    coverage = mix(coverage, 1.0, foam);
    // Already weighed by coverage, so nothing more is.
    outColor = MeshOutput(vec3(0.0), colour, coverage);
}
