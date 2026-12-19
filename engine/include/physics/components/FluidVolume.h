#pragma once

#include <core/metadata/EditorVisual.h>
#include <ecs/ComponentAnnotations.h>
#include <math/Vec.h>

// A sensor whose inside is fluid up to a level surface, the top of its collider
// (docs/physics/fluid-volumes.md).
struct SENCHA_COMPONENT("sencha.fluid_volume")
       SENCHA_SCHEMA("fluid_volume")
       SENCHA_SCENE_CHUNK("FLUD")
FluidVolume
{
    SENCHA_FIELD("flow")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Metres per second the fluid carries what is in it, along the volume's own axes.")
    Vec3d Flow = Vec3d::Zero();

    SENCHA_FIELD("density_scale")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Multiplies the buoyancy of every body in it: 1 is water, more floats heavier things.")
    float DensityScale = 1.0f;

    SENCHA_FIELD("linear_drag")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How strongly the fluid slows a body moving through it.")
    float LinearDrag = 1.0f;

    SENCHA_FIELD("angular_drag")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How strongly the fluid slows a body turning in it.")
    float AngularDrag = 0.05f;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/FluidVolume.sencha.h>
#endif

template <>
struct ComponentEditorVisual<FluidVolume>
{
    static constexpr std::optional<EditorVisual> Value = EditorVisual{
        .VisualKind = EditorVisual::Kind::VolumeTint,
        .AssetPath = {},
        .Fill = { 0.02f, 0.25f, 0.7f, 0.2f },
        .Edge = { 0.1f, 0.5f, 1.0f, 0.95f },
    };
};
