#include <app/FluidRippleExtraction.h>

#include <ecs/StoragePartitionSet.h>
#include <math/geometry/3d/AabbTransform.h>
#include <math/geometry/3d/Frustum.h>
#include <render/FluidRippleMap.h>
#include <render/RenderViewRecords.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/WorldGravity.h>

#include <algorithm>
#include <cmath>

namespace
{
// Whether any of a box lies over or under the map.
bool ReachesMap(const FluidRipplePlace& place, const Aabb3d& bounds)
{
    const Vec2d middle = place.TexelOf(bounds.Center());
    const Vec3d half = bounds.HalfExtent();
    const auto reaches = [&](const Vec3d& axis, float at) {
        const float reach = (half.X * std::abs(axis.X) + half.Y * std::abs(axis.Y) + half.Z * std::abs(axis.Z))
                          / FluidRippleMap::kTexelMetres;
        return at + reach > 0.0f && at - reach < static_cast<float>(FluidRippleMap::kTexels);
    };
    return reaches(place.AlongU, middle.X) && reaches(place.AlongV, middle.Y);
}

bool IsInView(const RenderViewFrame& view, const Aabb3d& bounds)
{
    return Frustum::FromViewProjection(view.Camera.ViewProjection).IntersectsAabb(bounds);
}

bool IsInAView(const RenderViewRecords& views, const Aabb3d& bounds)
{
    return IsInView(views.Main(), bounds)
        || std::ranges::any_of(views.Linked(), [&](const RenderViewFrame& view) { return IsInView(view, bounds); });
}
} // namespace

void FluidRippleExtraction::Extract(World& world, const StoragePartitionSet& partitions,
                                    const StaticMeshCache& meshes, const RenderViewRecords& views,
                                    FluidRippleMap& map)
{
    map.Clear();
    const FluidImpulses* impulses = world.TryGetResource<FluidImpulses>();
    if (impulses == nullptr || !world.IsRegistered<FluidVolume>() || !world.IsRegistered<StaticMeshComponent>())
        return;
    const CameraRenderData& eye = views.Main().Camera;
    const Gravity gravity = WorldGravityOf(world);
    map.Place = FluidRipplePlaceAround(eye, gravity);
    map.Seconds = eye.TimeSeconds;
    map.GravityStrength = gravity.Strength;
    map.Impulses.assign(impulses->All().begin(), impulses->All().end());

    // Every drawn mesh of `tops` that lies on the map, as one the waves run on or one they turn back at.
    const auto addTops = [&](auto& tops, bool areSolid) {
        tops.In(world).ForEachChunkIn(partitions, [&](auto& view) {
            const auto drawn = view.template Read<StaticMeshComponent>();
            const auto places = view.template Read<WorldTransform>();
            for (std::uint32_t index = 0; index < view.Count(); ++index)
            {
                const GpuStaticMesh* mesh = drawn[index].Visible ? meshes.Get(drawn[index].Mesh) : nullptr;
                if (mesh == nullptr)
                    continue;
                const Mat4 toWorld = places[index].Value.ToMat4();
                const Aabb3d bounds = TransformAabb(mesh->LocalBounds, toWorld);
                if (!ReachesMap(map.Place, bounds))
                    continue;
                map.Surfaces.push_back({ .VertexBuffer = mesh->VertexBuffer,
                                         .IndexBuffer = mesh->IndexBuffer,
                                         .IndexCount = mesh->IndexCount,
                                         .World = toWorld,
                                         .IsSolid = areSolid });
                map.IsSeen = map.IsSeen || (!areSolid && IsInAView(views, bounds));
            }
        });
    };
    addTops(Surfaces, false);
    if (world.IsRegistered<FluidSolidTile>())
        addTops(Solids, true);
}
