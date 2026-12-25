#pragma once

#include <physics/CollisionShape.h>

#include <utility>

class CollisionShapeCache;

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
