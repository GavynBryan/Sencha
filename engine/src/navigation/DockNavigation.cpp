#include <navigation/DockNavigation.h>

#include "NavQueryContextBackend.h"
#include "NavQueryPlan.h"
#include "NavTileMeshBackend.h"
#include "ZoneNavigationBackend.h"

#include <math/geometry/3d/Aabb3d.h>
#include <navigation/NavigationQuery.h>
#include <navigation/ZoneNavigation.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/RuntimeWorld.h>
#include <zone/ZoneHunting.h>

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

    Vec3d Local(const ApertureFrame& frame, const Vec3d& point)
    {
        const Vec2d across = ApertureCoordinates(frame, point);
        return Vec3d{ across.X, across.Y, ApertureSignedDistance(frame, point) };
    }

    Vec3d FromLocal(const ApertureFrame& frame, const Vec3d& local)
    {
        return frame.Origin + frame.Right * local.X + frame.Up * local.Y + frame.Normal * local.Z;
    }

    float Spread(float right, float up, float normal, const Vec3d& half)
    {
        return std::abs(right) * half.X + std::abs(up) * half.Y + std::abs(normal) * half.Z;
    }
}

std::optional<NavLocation> NavApertureMouth(const ZoneNavigation& zone, NavQueryContext& context,
                                            const NavQueryRequest& request, const ApertureFrame& frame,
                                            NavApertureSides sides, std::span<const std::uint64_t> within)
{
    NavQueryContext::Backend& ctx = context.GetBackend();
    NavQueryPlan plan;
    if (PlanNavQuery(zone, ctx, request, plan) != NavStatus::Success)
        return std::nullopt;

    const Vec3d half{ frame.HalfExtents.X + kMouthReach, frame.HalfExtents.Y + kMouthReach, kMouthDepth };
    const Aabb3d mouth(Vec3d{ -half.X, -half.Y, sides == NavApertureSides::Front ? 0.0f : -kMouthDepth }, half);
    float center[3];
    CopyToDetour(frame.Origin, center);
    const float extents[3] = {
        Spread(frame.Right.X, frame.Up.X, frame.Normal.X, half),
        Spread(frame.Right.Y, frame.Up.Y, frame.Normal.Y, half),
        Spread(frame.Right.Z, frame.Up.Z, frame.Normal.Z, half),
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
            local.push_back(Local(frame, FromDetour(&tile->verts[poly->verts[v] * 3])));
        const std::vector<Vec3d> inside = ClipConvexPolygon(local, mouth);
        if (inside.empty())
            continue;
        Vec3d middle = Vec3d::Zero();
        for (const Vec3d& point : inside)
            middle = middle + point;
        middle = FromLocal(frame, middle * (1.0f / static_cast<float>(inside.size())));
        const float distance = (middle - frame.Origin).Magnitude();
        if (best && distance >= bestDistance)
            continue;
        best = NavLocation{ plan.Zone->Zone, plan.Zone->Generation, plan.ProfileIndex, 0, ref, middle };
        bestDistance = distance;
    }
    return best;
}

std::optional<NavLocation> NavApertureLanding(const ZoneNavigation& beyond, NavQueryContext& context,
                                              const NavQueryRequest& request, const ApertureFrame& frame)
{
    const float across = std::max(frame.HalfExtents.X, frame.HalfExtents.Y) + kMouthReach;
    const NavProjectResult landed = NavProjectPoint(beyond, context, request, frame.Origin + frame.Normal * kMouthDepth,
                                                    Vec3d{ across, kLandingDrop, across });
    return landed.Status == NavStatus::Success ? std::optional<NavLocation>(landed.Location) : std::nullopt;
}

std::optional<Vec3d> NavZoneLanding(const RuntimeWorld& runtime, const DockEndpoint& dock)
{
    const ZoneNavigation* beyond = FindZoneNavigation(runtime, dock.OtherZone);
    const GameplayTagRegistry* tags = runtime.Entities().TryGetResource<GameplayTagRegistry>();
    if (beyond == nullptr || beyond->ProfileCount() == 0 || tags == nullptr)
        return std::nullopt;
    NavQueryRequest request;
    request.Zone = dock.OtherZone;
    request.Profile = tags->FindTag(beyond->ProfileName(0));
    NavQueryContext context;
    const std::optional<NavLocation> landed = NavApertureLanding(*beyond, context, request, dock.Frame);
    return landed.has_value() ? std::optional(landed->Position) : std::nullopt;
}

void InstallNavigationZoneLanding(World& world)
{
    InstallZoneLanding(world, &NavZoneLanding);
}
