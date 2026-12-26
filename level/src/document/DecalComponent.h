#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <math/Angle.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/DecalClip.h>
#include <render/Material.h>
#include <world/ComponentAssetOwnership.h>

#include <cmath>
#include <cstdint>

// A picture pressed onto the surfaces inside a box about the entity: docs/renderer/decals.md. Authoring
// only: the cook lays it as meshes and strips it.
struct SENCHA_COMPONENT("decal")
       SENCHA_SCHEMA("decal")
       SENCHA_SCENE_CHUNK("DECL")
       SENCHA_PLACEABLE("Decal")
       SENCHA_PLACE_ICON("texture")
Decal
{
    SENCHA_FIELD("material")
    SENCHA_ASSET(Material)
    SENCHA_TOOLTIP("The picture: a material whose alpha mode is decal.")
    MaterialHandle Material = {};

    SENCHA_FIELD("size")
    SENCHA_TOOLTIP("Metres: the picture's width and height.")
    Vec2d Size = Vec2d{ 1.0f, 1.0f };

    SENCHA_FIELD("depth")
    SENCHA_TOOLTIP("Metres the box reaches, half in front of the entity and half behind. More goes round a corner.")
    float Depth = 0.25f;

    SENCHA_FIELD("order")
    SENCHA_TOOLTIP("Where two decals overlap, the one with the higher order lies on top.")
    std::int32_t Order = 0;

    SENCHA_FIELD("angle")
    SENCHA_LABEL("Largest angle")
    SENCHA_DEGREES
    SENCHA_TOOLTIP("How far a surface may turn away from the picture and still take it, from zero to 90.")
    float LargestFacingAngle = ToRadians(60.0f);
};

#if !defined(SENCHA_CODEGEN)
#  include "document/DecalComponent.sencha.h"
#endif

template <>
struct ComponentTraits<Decal> : SchemaAssetOwnership<Decal> {};

// The box of a decal whose entity stands at `toWorld`. Scale stretches it and never mirrors the picture.
[[nodiscard]] inline DecalBox DecalBoxOf(const Decal& decal, const Transform3f& toWorld)
{
    return DecalBox{ .Center = toWorld.Position,
                     .Rotation = toWorld.Rotation,
                     .Size = Vec3d(decal.Size.X * std::abs(toWorld.Scale.X), decal.Size.Y * std::abs(toWorld.Scale.Y),
                                   decal.Depth * std::abs(toWorld.Scale.Z)),
                     .LargestFacingAngle = decal.LargestFacingAngle };
}
