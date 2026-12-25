#pragma once

#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <physics/CollisionShapeLease.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidSolid.h>
#include <physics/components/FluidSolidTile.h>

#include <vector>

class CollisionShapeCache;
class StoragePartitionSet;

// Gives each FluidSolidTile's Collider the shape its corners make, on every machine. The shape is worked out
// from them, so it is never saved or sent. docs/physics/fluid-volumes.md, "Solid patches".
class FluidSolidColliders
{
public:
    explicit FluidSolidColliders(CollisionShapeCache& shapes) : Shapes(&shapes) {}

    // Before the bodies are matched to their colliders.
    void Sync(World& world, const StoragePartitionSet& partitions);

private:
    struct Shaped
    {
        EntityId Tile{};
        FluidSolidCornerWords From{};
        CollisionShapeLease Shape{};
    };

    void ForgetGone(const World& world);
    [[nodiscard]] Shaped& ShapedOf(EntityId tile);

    CollisionShapeCache* Shapes;
    CachedQuery<Query<Read<FluidSolidTile>, With<FluidSolid>, With<Collider>>> Tiles;
    std::vector<Shaped> Made;
    std::vector<EntityId> Changed; // scratch
};
