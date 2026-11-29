#include <navigation/DockNavigation.h>

#include "NavQueryContextBackend.h"
#include "NavQueryPlan.h"
#include "NavTileMeshBackend.h"
#include "ZoneNavigationBackend.h"

#include <math/geometry/3d/Aabb3d.h>
#include <navigation/NavigationQuery.h>
#include <navigation/ZoneNavigation.h>
#include <zone/WorldPartitionIndex.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
    // How far past a dock's rectangle, and in front of or behind its plane,
    // walkable surface still reaches its mouth.
    constexpr float kMouthReach = 0.75f;
    constexpr float kMouthDepth = 1.0f;
    // How far below a dock the floor it drops onto may lie.
    constexpr float kLandingDrop = 20.0f;

    class GatherPolygons final : public dtPolyQuery
    {
    public:
        explicit GatherPolygons(std::vector<dtPolyRef>& out) : Out(out) {}

        void process(const dtMeshTile*, dtPoly**, dtPolyRef* refs, int count) override
        {
            Out.insert(Out.end(), refs, refs + count);
        }

    private:
        std::vector<dtPolyRef>& Out;
    };

    Vec3d Local(const DockEndpoint& dock, const Vec3d& point)
    {
        const Vec3d offset = point - dock.Origin;
        return Vec3d{ offset.Dot(dock.Right), offset.Dot(dock.Up), offset.Dot(dock.Normal) };
    }

    Vec3d FromLocal(const DockEndpoint& dock, const Vec3d& local)
    {
        return dock.Origin + dock.Right * local.X + dock.Up * local.Y + dock.Normal * local.Z;
    }

    float Spread(float right, float up, float normal, const Vec3d& half)
    {
        return std::abs(right) * half.X + std::abs(up) * half.Y + std::abs(normal) * half.Z;
    }
}

std::optional<NavLocation> NavDockMouth(const ZoneNavigation& zone, NavQueryContext& context,
                                        const NavQueryRequest& request, const DockEndpoint& dock,
                                        std::span<const std::uint64_t> within)
{
    NavQueryContext::Backend& ctx = context.GetBackend();
    NavQueryPlan plan;
    if (PlanNavQuery(zone, ctx, request, plan) != NavStatus::Success)
        return std::nullopt;

    const Vec3d half{ dock.HalfExtents.X + kMouthReach, dock.HalfExtents.Y + kMouthReach, kMouthDepth };
    const Aabb3d mouth(half * -1.0f, half);
    float center[3];
    CopyToDetour(dock.Origin, center);
    const float extents[3] = {
        Spread(dock.Right.X, dock.Up.X, dock.Normal.X, half),
        Spread(dock.Right.Y, dock.Up.Y, dock.Normal.Y, half),
        Spread(dock.Right.Z, dock.Up.Z, dock.Normal.Z, half),
    };
    ctx.Gathered.clear();
    GatherPolygons gather(ctx.Gathered);
    if (dtStatusFailed(ctx.Query->queryPolygons(center, extents, &ctx.Filter, &gather)))
        return std::nullopt;
    std::sort(ctx.Gathered.begin(), ctx.Gathered.end());

    std::optional<NavLocation> best;
    float bestDistance = 0.0f;
    std::vector<Vec3d> local;
    for (const dtPolyRef ref : ctx.Gathered)
    {
        if (!within.empty() && !std::binary_search(within.begin(), within.end(), static_cast<std::uint64_t>(ref)))
            continue;
        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        if (dtStatusFailed(plan.Mesh->getTileAndPolyByRef(ref, &tile, &poly)))
            continue;
        local.clear();
        for (int v = 0; v < poly->vertCount; ++v)
            local.push_back(Local(dock, FromDetour(&tile->verts[poly->verts[v] * 3])));
        const std::vector<Vec3d> inside = ClipConvexPolygon(local, mouth);
        if (inside.empty())
            continue;
        Vec3d middle = Vec3d::Zero();
        for (const Vec3d& point : inside)
            middle = middle + point;
        middle = FromLocal(dock, middle * (1.0f / static_cast<float>(inside.size())));
        const float distance = (middle - dock.Origin).Magnitude();
        if (best && distance >= bestDistance)
            continue;
        best = NavLocation{ plan.Zone->Zone, plan.Zone->Generation, plan.ProfileIndex, 0, ref, middle };
        bestDistance = distance;
    }
    return best;
}

std::optional<NavLocation> NavDockLanding(const ZoneNavigation& beyond, NavQueryContext& context,
                                          const NavQueryRequest& request, const DockEndpoint& dock)
{
    const float across = std::max(dock.HalfExtents.X, dock.HalfExtents.Y) + kMouthReach;
    const NavProjectResult landed = NavProjectPoint(beyond, context, request, dock.Origin + dock.Normal * kMouthDepth,
                                                    Vec3d{ across, kLandingDrop, across });
    return landed.Status == NavStatus::Success ? std::optional<NavLocation>(landed.Location) : std::nullopt;
}

const DockEndpoint* NavFirstDockToward(const WorldPartitionIndex& index, ZoneId from, ZoneId to)
{
    if (from == to || !index.ContainsZone(from) || !index.ContainsZone(to))
        return nullptr;
    struct Reached
    {
        ZoneId Zone;
        const DockEndpoint* First = nullptr;
    };
    std::vector<Reached> reached{ { from, nullptr } };
    for (std::size_t next = 0; next < reached.size(); ++next)
    {
        const Reached at = reached[next];
        for (const DockEndpoint& dock : index.DocksFrom(at.Zone))
        {
            if (!EndpointAllowsOutgoing(dock.Side, dock.Directions)
                || std::ranges::any_of(reached, [&](const Reached& r) { return r.Zone == dock.OtherZone; }))
                continue;
            const DockEndpoint* first = at.First != nullptr ? at.First : &dock;
            if (dock.OtherZone == to)
                return first;
            reached.push_back({ dock.OtherZone, first });
        }
    }
    return nullptr;
}
