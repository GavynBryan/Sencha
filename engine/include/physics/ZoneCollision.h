#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <physics/CollisionShapeLease.h>

#include <cstddef>
#include <span>
#include <utility>

class CollisionShapeCache;
class Logger;
class World;
struct SmapCollision;

struct ZoneCollision
{
    // Invalid when nothing was attached.
    EntityId Collider;
    // Hold it for as long as the collider exists.
    CollisionShapeLease Shape;
};

// Puts a scene's cooked collision in `partition` as one static collider, or logs why `shape` cannot be
// restored. A surface whose gameplay tag nothing declares is logged and left as none.
[[nodiscard]] ZoneCollision AttachZoneCollision(World& world, CollisionShapeCache& cache, const SmapCollision& placed,
                                                std::span<const std::byte> shape, Logger& log,
                                                StoragePartitionId partition);
