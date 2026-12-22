#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <physics/CollisionShape.h>

#include <cstddef>
#include <span>
#include <utility>

class CollisionShapeCache;
class Logger;
class World;
struct SmapCollision;

// Keeps one shape in a cache until it goes. The cache must outlive it.
class CollisionShapeLease
{
public:
    CollisionShapeLease() = default;
    CollisionShapeLease(CollisionShapeCache& cache, CollisionShapeHandle shape)
        : Cache(&cache)
        , Shape(shape)
    {
    }
    ~CollisionShapeLease();

    CollisionShapeLease(CollisionShapeLease&& other) noexcept
        : Cache(std::exchange(other.Cache, nullptr))
        , Shape(std::exchange(other.Shape, {}))
    {
    }
    CollisionShapeLease& operator=(CollisionShapeLease&& other) noexcept
    {
        std::swap(Cache, other.Cache);
        std::swap(Shape, other.Shape);
        return *this;
    }

private:
    CollisionShapeCache* Cache = nullptr;
    CollisionShapeHandle Shape;
};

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
