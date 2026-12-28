#include "NavGeometryTracker.h"

#include <ecs/EntityOrderedMerge.h>
#include <ecs/World.h>
#include <physics/CollisionShapeTriangles.h>

#include <algorithm>
#include <bit>

namespace
{
    std::uint64_t HashShape(const Collider& collider)
    {
        std::uint64_t hash = 1469598103934665603ull;
        const auto mix = [&hash](std::uint64_t value)
        {
            hash ^= value;
            hash *= 1099511628211ull;
        };
        const CollisionShape& shape = collider.Shape;
        mix(static_cast<std::uint64_t>(shape.Type));
        for (const float value : { shape.HalfExtents.X, shape.HalfExtents.Y, shape.HalfExtents.Z,
                                   shape.Radius, shape.HalfHeight, shape.Center.X, shape.Center.Y,
                                   shape.Center.Z, shape.Orientation.X, shape.Orientation.Y,
                                   shape.Orientation.Z, shape.Orientation.W })
            mix(std::bit_cast<std::uint32_t>(value));
        return hash;
    }

    bool SamePose(const Transform3f& a, const Transform3f& b)
    {
        return a.Position == b.Position && a.Rotation == b.Rotation && a.Scale == b.Scale;
    }
}

void NavGeometryContributor::AppendTriangles(std::vector<Vec3d>& positions,
                                             std::vector<std::uint32_t>& indices) const
{
    std::vector<Vec3d> local;
    AppendShapeTriangles(Shape, local);
    for (const Vec3d& vertex : local)
    {
        indices.push_back(static_cast<std::uint32_t>(positions.size()));
        positions.push_back(Transform.TransformPoint(vertex));
    }
}

void NavGeometryTracker::Collect(World& world, ScanResult& result)
{
    Scanned.clear();
    if (!world.IsRegistered<NavigationGeometry>() || !world.IsRegistered<Collider>()
        || !world.IsRegistered<WorldTransform>())
        return;
    if (Colliders == nullptr)
        Colliders = std::make_unique<ColliderQuery>(world);

    Colliders->ForEachChunk([&](auto& view)
    {
        const auto colliders = view.template Read<Collider>();
        const auto transforms = view.template Read<WorldTransform>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            if (colliders[i].IsTrigger)
                continue;
            if (colliders[i].Mesh.IsValid())
            {
                ++result.SkippedMeshColliders;
                continue;
            }
            NavGeometryContributor& contributor = Scanned.emplace_back();
            contributor.Entity = view.Entity(i);
            contributor.ShapeHash = HashShape(colliders[i]);
            contributor.Shape = colliders[i].Shape;
            contributor.Transform = transforms[i].Value;
            Scratch.clear();
            AppendShapeTriangles(contributor.Shape, Scratch);
            contributor.Bounds = Aabb3d::Empty();
            for (const Vec3d& vertex : Scratch)
                contributor.Bounds.ExpandToInclude(contributor.Transform.TransformPoint(vertex));
        }
    });
    std::ranges::sort(Scanned, {}, &NavGeometryContributor::Entity);
    result.Contributors = Scanned.size();
}

float NavGeometryTracker::FarthestMove(const NavGeometryContributor& before, const NavGeometryContributor& now)
{
    if (SamePose(before.Transform, now.Transform))
        return 0.0f;
    Scratch.clear();
    AppendShapeTriangles(now.Shape, Scratch);
    float farthest = 0.0f;
    for (const Vec3d& vertex : Scratch)
        farthest = std::max(farthest,
                            Vec3d::Distance(before.Transform.TransformPoint(vertex), now.Transform.TransformPoint(vertex)));
    return farthest;
}

NavGeometryTracker::ScanResult NavGeometryTracker::Scan(World& world, float moveThreshold,
                                                        std::vector<Aabb3d>& changed)
{
    ScanResult result;
    Collect(world, result);

    std::vector<NavGeometryContributor> next;
    next.reserve(Scanned.size());
    const auto removed = [&](const NavGeometryContributor& before) { changed.push_back(before.Bounds); };
    const auto added = [&](const NavGeometryContributor& now)
    {
        changed.push_back(now.Bounds);
        next.push_back(now);
    };
    const auto stayed = [&](const NavGeometryContributor& before, const NavGeometryContributor& now)
    {
        if (before.ShapeHash == now.ShapeHash && FarthestMove(before, now) <= moveThreshold)
        {
            next.push_back(before);
            return;
        }
        changed.push_back(before.Bounds);
        changed.push_back(now.Bounds);
        next.push_back(now);
    };
    MergeByEntity<NavGeometryContributor>(Current, Scanned, removed, added, stayed);
    Current = std::move(next);
    return result;
}
