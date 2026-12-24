#pragma once

#include <core/identity/Id.h>
#include <math/geometry/3d/Transform3d.h>
#include <runtime/spawn/SceneSpawnOverlay.h>
#include <runtime/spawn/SceneSpawnService.h>

#include <optional>
#include <string>

// Where a body stands and what it keeps over its prefab when it comes back.
struct RestoredBody
{
    // None when the body stands at Arrival instead, or its saved place did not read.
    std::optional<Transform3f> Root;
    SceneSpawnOverlay Overlay;
    PersistentEntityId Arrival;
};

// World resource: the local participant's next body, taken by its next spawn.
// Every level change clears it before a restore can fill it again.
struct RestoredBodies
{
    std::optional<RestoredBody> Local;
    // The spawn that took Local, until it lands or ends.
    SceneSpawnId LocalSpawn;
    // Why the spawn that took Local did not land, until the restore reads it.
    std::string Refusal;
};
