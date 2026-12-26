#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// What the top of a fluid mirrors, for sencha_fluid_surface.frag.glsl to read: the scene on screen, and the
// room's picture elsewhere.

#include "mesh_view.glsli"
#include "shadow_sampling.glsli"
#include "probe_sampling.glsli"
#include "reflection_sampling.glsli"
#include "mesh_material.glsli"
#include "lighting.glsli"
#include "scene_behind.glsli"
#include "scene_reflection.glsli"
#include "fluid_surface.glsli"
#include "fluid_ripples.glsli"
#include "fluid_facing.glsli"
#include "fluid_mirror.glsli"

layout(location = 0) out vec4 outColor;

// A fluid looked down on mirrors too little for anyone to tell where it shows a thing. Under the first reflectance the
// screen is not searched, and what is found fades in fully by the second.
const float TOO_FAINT_TO_PLACE = 0.03;
const float PLAIN_TO_SEE = 0.05;

void main()
{
    // From below it mirrors its own depths, and needs no picture of the room.
    bool seenFromAbove = inEyeAbove > 0.0 && gl_FrontFacing;
    // No depth is tested here: the scene's has another size.
    if (!seenFromAbove || MetresToSceneAt(gl_FragCoord.xy * MIRRORED_PIXEL_WIDTH) <= 0.0)
        discard;

    FluidFacing facing = FluidFacingHere();
    vec3 mirrorward = reflect(-facing.ToEye, facing.Rippled);
    float reflectance = SchlickReflectance(dot(facing.Rippled, facing.ToEye));
    vec3 mirrored = RoomToward(mirrorward);
    if (reflectance > TOO_FAINT_TO_PLACE)
    {
        SceneReflection scene = ReflectScene(inWorldPos, mirrorward);
        float weight = scene.Weight * smoothstep(TOO_FAINT_TO_PLACE, PLAIN_TO_SEE, reflectance);
        mirrored = mix(mirrored, scene.Radiance, weight);
    }
    outColor = MirroredOutput(mirrored);
}
