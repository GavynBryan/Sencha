#version 450

// The view from inside a fluid. Params (SubmergedEffectParams::ToParams):
//   params[0]  rgb the fluid's colour, linear; a how much is lost a metre
//   params[1]  xyz up, in view space; w metres from the eye up to the surface
//   params[2]  x how far the picture sways, as a fraction of its height

#include "post_effect.glsli"

// How much less of the fluid's own colour is lost than of the others, so it carries furthest.
const float kOwnColourKept = 0.6;
// The fluid is brighter toward the surface than straight down.
const float kLightFromBelow = 0.5;
// The sway dies away this close to the picture's edge, past which there is nothing to show.
const float kStillEdge = 0.08;

vec2 Sway(vec2 uv)
{
    float t = post.wallSeconds;
    vec2 wave = vec2(sin(uv.y * 9.0 + t * 1.1) + 0.5 * sin(uv.y * 21.0 - t * 1.7),
                     sin(uv.x * 11.0 - t * 0.9) + 0.5 * sin(uv.x * 25.0 + t * 1.3));
    vec2 inside = smoothstep(vec2(0.0), vec2(kStillEdge), min(uv, 1.0 - uv));
    vec2 squared = vec2(post.texelSize.x / post.texelSize.y, 1.0);
    return wave * squared * inside.x * inside.y * post.params[2].x * post.weight;
}

// How much of the way to `position` is through the fluid.
float MetresOfFluid(vec3 position)
{
    float seen = length(position);
    float rise = dot(position, post.params[1].xyz);
    float depth = post.params[1].w;
    return rise > depth ? seen * depth / rise : seen;
}

void main()
{
    vec2 uv = vUv + Sway(vUv);
    vec4 scene = SampleScene(uv);
    vec3 position = SceneViewPosition(uv);

    vec3 colour = post.params[0].rgb;
    vec3 own = colour / max(max(colour.r, max(colour.g, colour.b)), 1e-4);
    vec3 lost = post.params[0].a * (1.0 - kOwnColourKept * own);
    vec3 left = exp(-lost * MetresOfFluid(position));

    float lookingUp = 0.5 + 0.5 * dot(normalize(position), post.params[1].xyz);
    vec3 fluid = colour * mix(kLightFromBelow, 1.0, lookingUp);
    outColor = vec4(mix(scene.rgb, mix(fluid, scene.rgb, left), post.weight), scene.a);
}
