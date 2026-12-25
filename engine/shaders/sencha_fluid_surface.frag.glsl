#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// The level top of a fluid, from above and from below. Its material's values are in
// docs/physics/fluid-volumes.md, "How it looks".

#include "mesh_view.glsli"
#include "shadow_sampling.glsli"
#include "probe_sampling.glsli"
#include "reflection_sampling.glsli"
#include "mesh_material.glsli"
#include "lighting.glsli"
#include "scene_behind.glsli"
#include "fluid_light.glsli"
#include "fluid_surface.glsli"
#include "fluid_ripples.glsli"

// From sencha_fluid_surface.vert.glsl.
layout(location = 7) flat in float inEyeAbove;
layout(location = 8) in vec3 inSwellLean;
layout(location = 9) in vec3 inCornerDiffuse;

layout(location = 0) out vec4 outColor;

// Water's, against air.
const float REFRACTIVE_INDEX = 1.33;
const float FACING_REFLECTANCE = 0.02;

// The second layer of ripples: smaller, slower and the other way, so neither is seen to repeat.
const float SECOND_LAYER_SCALE = 2.7;
const vec2 FIRST_DRIFT = vec2(0.83, 0.56);
const vec2 SECOND_DRIFT = vec2(-0.47, 0.36);

// How far aside a shadow on it is read for each unit a ripple leans, which breaks the shadow's edge.
const float SHADOW_METRES = 0.3;

// The slopes over which a wave breaks into foam.
const float BREAKS_FROM = 0.35;
const float BREAKS_BY = 0.9;

vec2 RippleSlope(vec2 uv)
{
    return texture(BindlessTextures[pushData.NormalTextureIndex], uv).xy * 2.0 - 1.0;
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
    return FACING_REFLECTANCE + (1.0 - FACING_REFLECTANCE) * SchlickRise(cosine);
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

vec3 RoomToward(vec3 direction)
{
    RoomReflection room = ReflectRoom(inWorldPos, direction, clamp(pushData.RoughnessFactor, 0.0, 1.0));
    return mix(AmbientToward(direction), room.Radiance, room.Weight);
}

// How much the surface shows of the light on it: of the diffuse light, by colour, and of the highlights.
struct LightWeights
{
    vec3 Diffuse;
    float Highlight;
};

// `colour` with the lights added, but for what `inCornerDiffuse` holds. Every light goes straight into `colour`,
// for the reason in docs/renderer/material-shaders.md, "What is held through the lights". `toEye` is on the
// surface's upper side, where the lights are.
vec3 AddLights(vec3 colour, LightWeights weights, vec3 up, vec3 rippled, vec3 toEye)
{
    float exponent = SpecularExponent(clamp(pushData.RoughnessFactor, 0.0, 1.0));
    // Past this a highlight has under 2^-24 of its brightest.
    float highlightCutoffCosine = exp2(-24.0 / exponent);
    // The mirrored ray is at most twice as far from the light as the normal is from halfway to it.
    float mirrorCutoffCosine = 2.0 * highlightCutoffCosine * highlightCutoffCosine - 1.0;
    vec3 mirrorward = reflect(-toEye, rippled);
    vec3 shadowed = inWorldPos + (rippled - up * dot(rippled, up)) * SHADOW_METRES;
    uint count = min(frame.LightCount, MAX_LIGHTS);
    for (uint i = 0u; i < count; ++i)
    {
        GpuLight light = frame.Lights[i];
        CONTINUE_UNLESS_LIGHT_LIVE(light, false);
        CONTINUE_UNLESS_LIGHT_IN_RANGE(light, inWorldPos)
        bool litAtCorners = IsLitAtCorners(light);
        vec3 toLight = light.PositionRange.xyz - inWorldPos;
        // The others owe their diffuse light here, highlight or none.
        if (litAtCorners && dot(mirrorward, toLight) < mirrorCutoffCosine * length(toLight))
            continue;
        ArrivingLight arriving = LightArriving(light, inWorldPos);
        vec3 irradiance = arriving.Radiance * WrappedDiffuse(dot(rippled, arriving.Toward), 0.0)
                        * ResolveSingleShadowVisibility(light, shadowed, up);
        vec3 diffuseWeight = litAtCorners ? vec3(0.0) : weights.Diffuse;
        float highlight = HighlightStrength(rippled, arriving.Toward, toEye, exponent);
        colour += irradiance * (diffuseWeight + weights.Highlight * highlight);
    }
    return colour;
}

// Where what stands behind it comes within the foam's depth of the surface, with a ragged edge.
float FoamAt(float metresDown, vec2 slope)
{
    float edge = FoamMetres() * (1.0 + 0.5 * slope.x);
    return clamp(FoamStrength() * (1.0 - smoothstep(0.0, edge, metresDown)), 0.0, 1.0);
}

// Where a wave stands steep enough to break.
float FoamOfRipples(vec3 lean)
{
    return clamp(FoamStrength() * smoothstep(BREAKS_FROM, BREAKS_BY, length(lean)), 0.0, 1.0);
}

void main()
{
    // The far side of a wave, which the near side covers.
    bool above = inEyeAbove > 0.0;
    if (gl_FrontFacing != above)
        discard;

    vec3 up = normalize(inWorldNormal);
    SurfaceAxes axes = AxesOf(up);
    vec2 slope = DriftingSlope(axes);
    vec3 drifting = (axes.U * slope.x + axes.V * slope.y) * pushData.NormalScale;
    vec3 waves = LeanOfRipples(inWorldPos);
    vec3 rippled = normalize(up + inSwellLean + drifting + waves);
    vec3 toEye = normalize(frame.ViewPositionTime.xyz - inWorldPos);

    // All that needs no light comes before AddLights, so that little is held through its loop.
    SeenThrough behind = SeeThrough(rippled - up * dot(rippled, up), toEye, above);
    // Seen from below, what is behind the surface is air.
    float hidden = above ? pushData.BaseColor.a * (1.0 - exp(-behind.Metres / ClearMetres())) : 0.0;
    float foam = above ? max(FoamAt(MetresToSceneBehind() * dot(toEye, up), slope), FoamOfRipples(waves)) : 0.0;

    // From below, lights shine through where an eye mirrored to above the surface would see them glint.
    vec3 toEyeAbove = above ? toEye : reflect(toEye, up);
    toEyeAbove = normalize(toEyeAbove + up * max(1e-3 - dot(toEyeAbove, up), 0.0));
    float cosine = clamp(dot(rippled, toEyeAbove), 0.0, 1.0);
    float reflected = above ? SchlickReflectance(cosine) : ReflectanceFromBelow(cosine);
    float coverage = 1.0 - (1.0 - hidden) * (1.0 - reflected);

    vec3 mirrorward = reflect(-toEye, rippled);
    // The fluid's own colour is seen through the surface from above, and mirrored by it from below.
    float fluidShown = above ? hidden * (1.0 - reflected) : reflected * FluidLightToward(dot(mirrorward, up));
    vec3 roomMirrored = above ? RoomToward(mirrorward) * reflected : vec3(0.0);
    LightWeights weights = LightWeights(mix(pushData.BaseColor.rgb * fluidShown, vec3(1.0), foam), 1.0 - foam);

    // Blending leaves this much of what is straight behind, blended surfaces there included, so what is
    // seen instead goes on as the difference.
    vec3 seenBent = behind.Change * (1.0 - coverage);
    vec3 colour = (roomMirrored + seenBent) * (1.0 - foam) + (AmbientToward(up) + inCornerDiffuse) * weights.Diffuse;
    colour = AddLights(colour, weights, up, rippled, toEyeAbove);
    // Already weighed by coverage, so nothing more is.
    outColor = MeshOutput(vec3(0.0), colour, mix(coverage, 1.0, foam));
}
