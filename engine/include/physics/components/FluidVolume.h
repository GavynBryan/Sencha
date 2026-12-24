#pragma once

#include <assets/data/DataAssetHandle.h>
#include <core/metadata/EditorVisual.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <world/ComponentAssetOwnership.h>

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

    SENCHA_FIELD("fog_color")
    SENCHA_COLOR
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("What distance fades into for an eye inside it.")
    Vec<3> FogColor = Vec<3>(0.015f, 0.13f, 0.15f);

    SENCHA_FIELD("fog_density")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How fast what is seen from inside fades: at 0.3, half of any "
                   "colour but the fluid's own is gone after about two metres.")
    float FogDensity = 0.3f;

    SENCHA_FIELD("ripple")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How far the view from inside sways, as a fraction of its height.")
    float Ripple = 0.004f;

    SENCHA_FIELD("surface_cell")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Metres across the squares its surface is cut into, from 0.1 to 4. Waves move their corners, "
                   "and lamps without shadows light them. Smaller shows shorter waves and costs more.")
    float SurfaceCell = 0.5f;

    SENCHA_FIELD("splash_cue")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("A cue presented where something goes through its surface hard enough to throw it up.")
    GameplayTagId SplashCue{};

    SENCHA_FIELD("submerged_mix")
    SENCHA_DATA_ASSET("mix.state")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("The mix state in force while the listener is inside this volume. Name one that muffles the "
                   "world, or it sounds as dry inside as outside.")
    DataAssetHandle SubmergedMix{};
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/FluidVolume.sencha.h>
#endif

template <>
struct ComponentTraits<FluidVolume> : SchemaAssetOwnership<FluidVolume>
{
};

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
