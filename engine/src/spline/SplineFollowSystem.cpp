#include <spline/SplineFollowSystem.h>

#include <app/GameContexts.h>
#include <ecs/World.h>
#include <math/geometry/3d/CubicSpline.h>
#include <spline/Spline.h>
#include <spline/SplineTravel.h>
#include <world/SimulationTimeline.h>
#include <world/relocation/Relocation.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/NearestAbove.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace
{
constexpr float kFlat = 1e-4f; // what a scale has to leave of a metre

struct Advanced
{
    SplineTravel Travel;
    bool Jumped = false; // to the other end
};

// In the curve's own metres.
Advanced Advance(const CubicSpline& curve, const SplineTravel& from, const SplinePace& pace, SplineEnd atEnd, double seconds)
{
    const double length = curve.Length();
    const double end = from.Backwards ? 0.0 : length;
    if (!curve.IsClosed() && atEnd != SplineEnd::StartAgain)
    {
        SplineTravel to = TravelTowards(from, pace, end, seconds);
        if (atEnd == SplineEnd::TurnBack && to.Distance == end && pace.Speed > 0.0f)
            to.Backwards = !to.Backwards;
        return { .Travel = to };
    }
    SplineTravel to = TravelOn(from, pace, seconds);
    if (to.Speed == 0.0f)
        return { .Travel = to };
    const double turns = std::floor(to.Distance / length);
    to.Distance -= turns * length;
    return { .Travel = to, .Jumped = turns != 0.0 && !curve.IsClosed() };
}

double DistanceOn(const CubicSpline& curve, double distance)
{
    const double length = curve.Length();
    if (!std::isfinite(distance) || length <= 0.0)
        return 0.0;
    return curve.IsClosed() ? distance - std::floor(distance / length) * length : std::clamp(distance, 0.0, length);
}

// Metres of the world to one of the curve's, where it is.
float StretchAt(const Transform3f& toWorld, const CubicSpline& curve, double distance)
{
    const Vec3d& scale = toWorld.Scale;
    if (scale.X == scale.Y && scale.Y == scale.Z)
        return std::abs(scale.X);
    return toWorld.TransformVector(curve.At(distance).Direction).Magnitude();
}

std::optional<Quatf> RotationAlong(const Transform3f& toWorld, const SplinePoint& at)
{
    const Vec3d way = toWorld.TransformVector(at.Direction);
    const Vec3d side = way.Cross(toWorld.TransformVector(at.Up));
    if (way.Magnitude() < kFlat || side.Magnitude() < kFlat * kFlat)
        return std::nullopt;
    const Vec3d ahead = way.Normalized();
    const Vec3d right = side.Normalized();
    return Quatf::FromBasis(right, right.Cross(ahead), -ahead).Normalized();
}

// In the world; with no rotation it keeps the one it has.
void Put(World& world, EntityId entity, const Vec3d& position, const std::optional<Quatf>& rotation, bool isPlaced)
{
    const Parent* parent = world.TryGetIfRegistered<Parent>(entity);
    const bool isRoot = parent == nullptr || !world.IsAlive(parent->Entity);
    if (isPlaced && isRoot)
        PlaceEntity(world, entity, position);
    const Transform3f above = isRoot ? Transform3f::Identity() : ComposeWorldTransform(world, parent->Entity);
    Transform3f& local = world.TryGet<LocalTransform>(entity)->Value;
    local.Position = above.InverseTransformPoint(position);
    if (rotation)
        local.Rotation = (above.Rotation.Inverse() * *rotation).Normalized();
    if (isPlaced && !isRoot)
        RequestTransformHistorySnap(world, entity);
}

void Follow(World& world, EntityId entity, double seconds)
{
    SplineFollower& follower = *world.TryGet<SplineFollower>(entity);
    const EntityId spline = ResolvePersistableRef(world, follower.Spline);
    const CubicSpline* curve = SplineCurveOf(world, spline);
    // One that hangs from the follower would run away from it.
    const bool hangsFromIt = NearestAtOrAbove(world, spline, [&](EntityId above) { return above == entity; }).IsValid();
    if (curve == nullptr || hangsFromIt || world.TryGet<LocalTransform>(entity) == nullptr)
    {
        follower.CurrentSpeed = 0.0f;
        follower.PutOn = 0;
        return;
    }

    const Transform3f toWorld = ComposeWorldTransform(world, spline);
    const std::uint64_t revision = world.GetResource<SplineStore>().RevisionOf(spline);
    const bool isFirst = follower.PutOn == 0;
    bool isPlaced = follower.PutOn != revision;
    follower.PutOn = revision;
    follower.Distance = DistanceOn(*curve, follower.Distance);
    const float stretched = StretchAt(toWorld, *curve, follower.Distance);
    if (stretched <= kFlat || curve->Length() <= 0.0)
        follower.CurrentSpeed = 0.0f;
    else if (!isFirst)
    {
        const SplineTravel from{ .Distance = follower.Distance,
                                 .Speed = follower.CurrentSpeed / stretched,
                                 .Backwards = follower.Backwards };
        const SplinePace pace{ .Speed = follower.Moving ? follower.Speed / stretched : 0.0f,
                               .Acceleration = follower.Acceleration / stretched };
        const Advanced to = Advance(*curve, from, pace, follower.AtEnd, seconds);
        follower.Distance = to.Travel.Distance;
        follower.CurrentSpeed = to.Travel.Speed * stretched;
        follower.Backwards = to.Travel.Backwards;
        isPlaced = isPlaced || to.Jumped;
    }
    const SplinePoint at = curve->At(follower.Distance);
    const bool turns = follower.Facing == SplineFacing::Along;
    Put(world, entity, toWorld.TransformPoint(at.Position), turns ? RotationAlong(toWorld, at) : std::nullopt, isPlaced);
}
} // namespace

void SplineFollowSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<SplineFollower>() || !world.IsRegistered<Spline>())
        return;
    Found.clear();
    Followers.In(world).ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (IsSimulatedHere(world, view.Entity(row)))
                Found.push_back(view.Entity(row));
    });
    for (const EntityId entity : Found)
        Follow(world, entity, ctx.Time.DeltaSeconds);
}
