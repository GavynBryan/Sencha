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

void main()
{
    // From below it mirrors its own depths, and needs no picture of the room.
    bool seenFromAbove = inEyeAbove > 0.0 && gl_FrontFacing;
    // No depth is tested here: the scene's has another size.
    if (!seenFromAbove || MetresToSceneAt(gl_FragCoord.xy * MIRRORED_PIXEL_WIDTH) <= 0.0)
        discard;

    FluidFacing facing = FluidFacingHere();
    vec3 mirrorward = reflect(-facing.ToEye, facing.Rippled);
    float plainness = PlainnessOf(SchlickReflectance(dot(facing.Rippled, facing.ToEye)));
    vec3 mirrored = RoomToward(mirrorward);
    if (plainness > 0.0)
    {
        SceneReflection scene = ReflectScene(inWorldPos, mirrorward);
        mirrored = mix(mirrored, scene.Radiance, scene.Weight * plainness);
    }
    outColor = MirroredOutput(mirrored);
}
