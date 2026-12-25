#include <fluid/FluidSolidMeshSystem.h>

#include <app/GameContexts.h>
#include <ecs/World.h>
#include <fluid/FluidSolidGeometry.h>
#include <render/StaticMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/transform/TransformComponents.h>

#include <utility>

namespace
{
// Where a tile's first corner is along its own u and v, from the world's origin.
Vec2d CornerOf(const Transform3f& tile)
{
    return Vec2d(tile.Rotation.RotateVector(Vec3d(1.0f, 0.0f, 0.0f)).Dot(tile.Position),
                 tile.Rotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f)).Dot(tile.Position));
}
} // namespace

void FluidSolidMeshSystem::PresentationUpdate(PresentationUpdateContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<StaticMeshComponent>())
        return;
    Tiles.Find(world, ctx.Partitions);
    for (const EntityId tile : Tiles.Changed())
    {
        const StaticMeshComponent* authored = std::as_const(world).TryGet<StaticMeshComponent>(tile);
        const LocalTransform* place = std::as_const(world).TryGet<LocalTransform>(tile);
        if (authored == nullptr || place == nullptr)
            continue;
        const MeshGeometry slab =
            FluidSolidGeometry(*std::as_const(world).TryGet<FluidSolidTile>(tile),
                               *std::as_const(world).TryGet<FluidSolid>(tile), CornerOf(place->Value));
        // A tile may change on every tick, which a blocking upload would hold the frame up for.
        const StaticMeshCacheHandle mesh(
            Meshes, slab.Vertices.empty() ? StaticMeshHandle{} : Meshes->Create(slab, BufferMemory::HostVisible),
            StaticMeshCacheHandle::NoAttach);
        StaticMeshComponent drawn = *authored;
        drawn.Mesh = mesh.GetToken();
        (void)world.ReplaceComponent<StaticMeshComponent>(tile, drawn);
    }
}
