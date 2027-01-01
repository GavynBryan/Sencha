#include <physics/FluidSolidColliders.h>

#include <ecs/World.h>
#include <physics/CollisionShapeCache.h>
#include <physics/FluidSolidShape.h>
#include <physics/components/Collider.h>

#include <utility>

void FluidSolidColliders::Sync(World& world, const StoragePartitionSet& partitions)
{
    if (!world.IsRegistered<Collider>())
        return;
    Tiles.Find(world, partitions);
    for (const EntityId tile : Tiles.Gone())
        Made.erase(tile);
    for (const EntityId tile : Tiles.Changed())
    {
        Collider* collider = world.TryGet<Collider>(tile);
        if (collider == nullptr)
            continue;
        const FluidSolidSurface surface = SurfaceOf(FluidSolidSlabOf(*std::as_const(world).TryGet<FluidSolidTile>(tile),
                                                                     *std::as_const(world).TryGet<FluidSolid>(tile)));
        const CollisionShapeCache::IndexedTriangles faces{ .Points = surface.Points, .Indices = surface.Indices };
        const CollisionShapeHandle shape = Shapes->BuildMesh(faces).Shape;
        // The body made from the last one keeps it until it is made again.
        Made[tile] = CollisionShapeLease(*Shapes, shape);
        collider->Mesh = shape;
    }
}
