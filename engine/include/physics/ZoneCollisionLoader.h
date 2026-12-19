#pragma once

#include <ecs/StoragePartitionId.h>
#include <world/scene/SmapFormat.h>

#include <optional>
#include <string>

class CollisionShapeCache;
class World;

// Loads what a scene's .smap says its brushwork collides as into the requested
// storage partition, as one static collider. Zone import passes its hidden
// partition so collision becomes visible atomically with the rest of the zone.
// Returns whether there is a collider; there is none where nothing collides.
// Partition zero remains the explicit default for world-lifetime collision.
bool LoadZoneCollision(
    World& world,
    CollisionShapeCache& cache,
    const std::optional<SmapCollision>& collision,
    const std::string& cookedRoot,
    StoragePartitionId partition = StoragePartitionId::Default());
