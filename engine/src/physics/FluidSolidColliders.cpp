#include <physics/FluidSolidColliders.h>

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/CollisionShapeCache.h>
#include <physics/FluidSolidShape.h>

#include <algorithm>
#include <utility>

void FluidSolidColliders::Sync(World& world, const StoragePartitionSet& partitions)
{
    if (!world.IsRegistered<FluidSolidTile>() || !world.IsRegistered<FluidSolid>() || !world.IsRegistered<Collider>())
        return;
    ForgetGone(world);
    Changed.clear();
    Tiles.In(world).ForEachChunkIn(partitions, [&](auto& view) {
        const auto tiles = view.template Read<FluidSolidTile>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const auto made = std::ranges::find(Made, view.Entity(row), &Shaped::Tile);
            if (made == Made.end() || made->From != tiles[row].Corners)
                Changed.push_back(view.Entity(row));
        }
    });
    for (const EntityId entity : Changed)
    {
        const FluidSolidTile& tile = *std::as_const(world).TryGet<FluidSolidTile>(entity);
        const std::vector<Vec3d> triangles =
            FluidSolidTriangles(tile, *std::as_const(world).TryGet<FluidSolid>(entity));
        const CollisionShapeHandle shape = Shapes->BuildMesh(triangles).Shape;
        Shaped& shaped = ShapedOf(entity);
        shaped.From = tile.Corners;
        // The body made from the last one keeps it until it is made again.
        shaped.Shape = CollisionShapeLease(*Shapes, shape);
        world.TryGet<Collider>(entity)->Mesh = shape;
    }
}

void FluidSolidColliders::ForgetGone(const World& world)
{
    std::erase_if(Made, [&](const Shaped& shaped) {
        return !world.IsAlive(shaped.Tile) || !world.HasComponent<FluidSolidTile>(shaped.Tile);
    });
}

FluidSolidColliders::Shaped& FluidSolidColliders::ShapedOf(EntityId tile)
{
    const auto made = std::ranges::find(Made, tile, &Shaped::Tile);
    return made != Made.end() ? *made : Made.emplace_back(Shaped{ .Tile = tile });
}
