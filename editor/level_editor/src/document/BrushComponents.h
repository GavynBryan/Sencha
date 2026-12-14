#pragma once

#include "brush/BrushId.h"

#include <ecs/ComponentAnnotations.h>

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

// A brush the cook fits to its neighbours and never the other way round: it
// hides none of their faces and splits none of their edges.
struct SENCHA_COMPONENT("detail")
       SENCHA_SCHEMA("detail")
       SENCHA_SCENE_CHUNK("BDTL")
BrushDetail
{
};

#if !defined(SENCHA_CODEGEN)
#  include "document/BrushComponents.sencha.h"
#endif
