#include <spline/SplineFollowSystem.h>

#include <app/GameContexts.h>
#include <authored/AuthoredEventDispatcher.h>
#include <ecs/World.h>
#include <math/geometry/3d/CubicSpline.h>
#include <spline/Spline.h>
#include <spline/SplineArrivedEvent.h>
#include <spline/SplineJourney.h>
#include <world/SimulationTimeline.h>
#include <world/relocation/Relocation.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/NearestAbove.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string>

namespace
{
constexpr float kFlat = 1e-4f; // what a scale has to leave of a metre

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

// How long a metre of the curve is in the world: where the follower is, and where that is least.
struct CurveMetre
{
    float Here = 1.0f;
    float Least = 1.0f;
};

SplineJourneyStep Travel(const SplineFollower& follower, const SplineRoute& route, std::span<const SplineStop> stops,
                         const CurveMetre& metre, double seconds)
{
    const SplineJourney from{ .Travel = { .Distance = follower.Distance, .Speed = follower.CurrentSpeed / metre.Here },
                              .Backwards = follower.Backwards,
                              .WaitLeft = follower.WaitLeft };
    SplinePace pace{ .Speed = follower.Speed / metre.Here,
                     .Acceleration = follower.Acceleration / metre.Here,
                     .Braking = follower.Acceleration / metre.Here * (metre.Least / metre.Here) };
    const bool isSent = !follower.GoingTo.Empty();
    const std::optional<std::size_t> stop = isSent ? FindSplineStop(stops, follower.GoingTo.View()) : std::nullopt;
    if (stop && pace.Speed > 0.0f)
        return TravelToStop(route, from, pace, *stop, seconds);
    // One sent to a stop that is gone waits for it to be there again.
    if (isSent || !follower.Moving)
        pace.Speed = 0.0f;
    return TravelRoute(route, from, pace, seconds);
}

void Keep(SplineFollower& follower, const SplineJourneyStep& step, float stretched)
{
    follower.Distance = step.Now.Travel.Distance;
    follower.CurrentSpeed = step.Now.Travel.Speed * stretched;
    follower.Backwards = step.Now.Backwards;
    follower.WaitLeft = step.Now.WaitLeft;
    if (step.Arrived && !follower.GoingTo.Empty())
    {
        follower.GoingTo = {};
        follower.Moving = false;
    }
}

// What it arrived at this tick, if it did.
std::optional<SplineArrived> Follow(World& world, EntityId entity, double seconds)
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
        return std::nullopt;
    }

    const Transform3f toWorld = ComposeWorldTransform(world, spline);
    SplineStore& splines = world.GetResource<SplineStore>();
    const std::uint64_t revision = splines.RevisionOf(spline);
    const bool isFirst = follower.PutOn == 0;
    bool isPlaced = follower.PutOn != revision;
    follower.PutOn = revision;
    follower.Distance = DistanceOn(*curve, follower.Distance);
    const float stretched = StretchAt(toWorld, *curve, follower.Distance);
    const std::optional<SplineRoute> route = SplineRouteOf(world, spline, follower.AtEnd);
    std::optional<SplineArrived> arrived;
    if (stretched <= kFlat || !route)
        follower.CurrentSpeed = 0.0f;
    else if (!isFirst)
    {
        const std::span<const SplineStop> stops = SplineStopsOf(world, spline);
        const CurveMetre metre{ .Here = stretched, .Least = std::min(splines.LeastScaledBy(spline, toWorld.Scale), stretched) };
        const SplineJourneyStep step = Travel(follower, *route, stops, metre, seconds);
        Keep(follower, step, stretched);
        isPlaced = isPlaced || step.Jumped;
        if (step.Arrived)
            arrived = SplineArrived{ .Stop = step.Stop ? stops[*step.Stop].Key : std::string(), .Spline = spline };
    }
    const SplinePoint at = curve->At(follower.Distance);
    const bool turns = follower.Facing == SplineFacing::Along;
    Put(world, entity, toWorld.TransformPoint(at.Position), turns ? RotationAlong(toWorld, at) : std::nullopt, isPlaced);
    return arrived;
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
        if (const std::optional<SplineArrived> arrived = Follow(world, entity, ctx.Time.DeltaSeconds); arrived && Events != nullptr)
            (void)Events->Announce(entity, *arrived);
}
