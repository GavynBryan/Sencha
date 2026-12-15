#pragma once

#include "brush/BrushId.h"
#include "document/CleanupGroups.h"

#include <core/metadata/EnumSchema.h>
#include <ecs/ComponentAnnotations.h>

#include <array>
#include <cstdint>

// A brush is an editable polygon mesh; the component holds a stable BrushId
// into the EditorScene's BrushMeshStore (heavy mesh data kept out of the
// trivially-copyable component). (03-brush-representation.md §2.2)
//
// The id links the entity to its mesh in the BrushMeshStore sidecar; the mesh
// geometry itself is serialized by EditorDocument (§5). Persisted via
// SceneFieldCodec<BrushId>; the inspector renders it as non-editable.
struct SENCHA_COMPONENT("brush")
       SENCHA_SCHEMA("brush")
       SENCHA_SCENE_CHUNK("BRSH")
BrushComponent
{
    SENCHA_FIELD("id")
    BrushId Id;
};

// The dormant source of a brush baked to a StaticMesh: the entity swapped its
// BrushComponent for a StaticMeshComponent, but its polygon mesh stays in the
// BrushMeshStore under this id so the bake can be reverted (and the entity
// stays pickable through its source shape). Editor-only, like BrushComponent;
// the level cook strips it from the passthrough scene, so it never reaches the
// runtime.
struct SENCHA_COMPONENT("baked_brush")
       SENCHA_SCHEMA("baked_brush")
       SENCHA_SCENE_CHUNK("BKBR")
BakedBrushComponent
{
    SENCHA_FIELD("source")
    BrushId Source;
};

// A brush that encloses air rather than standing as geometry: what it means
// comes from the other components on its entity (a trigger, say). Volumes never
// cook, collide, light or block; Kyusu draws them translucent.
struct SENCHA_COMPONENT("volume")
       SENCHA_SCHEMA("volume")
       SENCHA_SCENE_CHUNK("VOLM")
BrushVolume
{
};

// A volume the cook turns into a physics sensor fitted to it, reporting what
// overlaps it to whatever else its entity carries (a trigger, say). Only an
// exact box cooks; anything else is refused by name.
struct SENCHA_COMPONENT("volume_sensor")
       SENCHA_SCHEMA("volume_sensor")
       SENCHA_SCENE_CHUNK("VSNS")
VolumeSensor
{
};

// Which brushes a brush cleans with when cooked (docs/editor/level-design.md,
// "Cleanup and collision").
enum class BrushCleanup : std::uint8_t
{
    Main,   // with every other Main brush, both ways
    Detail, // with other Detail brushes, and trimmed to fit Main
    Group,  // with the level's cleanup group it names
    None,   // cooked as drawn, and touches nothing
};

template <>
struct EnumSchema<BrushCleanup>
{
    static constexpr std::array Values = {
        EnumValue{ BrushCleanup::Main, "main", {}, "Cleans with every other Main brush." },
        EnumValue{ BrushCleanup::Detail, "detail", {}, "Cleans with Detail brushes and fits itself to Main." },
        EnumValue{ BrushCleanup::Group, "group", {}, "Cleans with the members of its cleanup group." },
        EnumValue{ BrushCleanup::None, "none", {}, "Cooks exactly as drawn." },
    };
};

// What a brush collides as in the game.
enum class BrushCollision : std::uint8_t
{
    AsDrawn,
    Box,  // the brush's box in its own frame
    Hull, // the convex hull of its vertices
    None,
};

template <>
struct EnumSchema<BrushCollision>
{
    static constexpr std::array Values = {
        EnumValue{ BrushCollision::AsDrawn, "as_drawn", {}, "Collides as its cooked faces." },
        EnumValue{ BrushCollision::Box, "box", {}, "Collides as its box in its own frame." },
        EnumValue{ BrushCollision::Hull, "hull", {}, "Collides as the convex hull of its vertices." },
        EnumValue{ BrushCollision::None, "none", {}, "Does not collide." },
    };
};

// How a brush cooks besides its shape. Editor-only: the cook reads and strips
// it. A brush without one cooks with these defaults.
struct SENCHA_COMPONENT("brush_cook")
       SENCHA_SCHEMA("brush_cook")
       SENCHA_SCENE_CHUNK("BCOK")
BrushCookSettings
{
    SENCHA_FIELD("cleanup")
    BrushCleanup Cleanup = BrushCleanup::Main;

    SENCHA_FIELD("group")
    CleanupGroupId Group;

    SENCHA_FIELD("collision")
    BrushCollision Collision = BrushCollision::AsDrawn;

    SENCHA_FIELD("visible_in_game")
    bool VisibleInGame = true;

    bool operator==(const BrushCookSettings&) const = default;
};

#if !defined(SENCHA_CODEGEN)
#  include "document/BrushComponents.sencha.h"
#endif
