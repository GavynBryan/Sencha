#pragma once

#include <ecs/EntityId.h>
#include <physics/CollisionShapeLease.h>
#include <physics/FluidSolidChanges.h>

#include <unordered_map>

class CollisionShapeCache;
class StoragePartitionSet;
class World;

// Gives each FluidSolidTile's Collider the shape its corners make, on every machine. The shape is worked out
// from them, so it is never saved or sent. docs/physics/fluid-volumes.md, "Solid patches".
class FluidSolidColliders
{
public:
    explicit FluidSolidColliders(CollisionShapeCache& shapes) : Shapes(&shapes) {}

    // Before the bodies are matched to their colliders.
    void Sync(World& world, const StoragePartitionSet& partitions);

private:
    CollisionShapeCache* Shapes;
    FluidSolidChanges Tiles;
    std::unordered_map<EntityId, CollisionShapeLease, EntityIdHash> Made;
};
