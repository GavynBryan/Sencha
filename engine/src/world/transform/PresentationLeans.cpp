#include <world/transform/PresentationLeans.h>

#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <time/FrameClock.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/TransformPropagation.h>

#include <algorithm>
#include <utility>

namespace
{
constexpr Transform3f kBodysOwnPose = Transform3f::Identity();
constexpr Quatf kPlacedAsBefore = Quatf::Identity();

bool IsRighting(const World& world, EntityId entity)
{
    const WorldTransformHistory* history =
        world.IsAlive(entity) ? world.TryGetIfRegistered<WorldTransformHistory>(entity) : nullptr;
    return history != nullptr && history->Stance == DrawnStance::Righting;
}

// A body carried whole, as a crate is, has nothing to come upright from.
bool WasKeptStandingThroughTiltedLink(const FrameRelocation& relocation)
{
    return relocation.PoseMapping.Rotation != relocation.Mapping.Rotation
        && !KeepsWorldUp(relocation.Mapping.Rotation);
}

bool AnyKeptStandingThroughTiltedLink(const World& world)
{
    const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
    return relocations != nullptr && std::ranges::any_of(relocations->All(), WasKeptStandingThroughTiltedLink);
}

// A jump that was no crossing followed leaves the lean behind. While a snap waits for its capture the body is
// still drawn where it leaned, and that capture ends the righting itself.
bool IsDrawnPastAJumpNotFollowed(const World& world, EntityId body, const WorldTransformHistory& history,
                                 std::uint32_t lastFollowed)
{
    return !SnapsAtNextCapture(history) && RelocationSerialOf(world, body) != lastFollowed;
}
} // namespace

void PresentationLeans::Advance(World& world, const PresentationTime& now, double duration)
{
    // A snap, a rest and a history lost and added again all end the righting on the component.
    DropThoseNotRighting(world);
    const FrameRelocations* relocations = std::as_const(world).TryGetResource<FrameRelocations>();
    if (duration > 0.0 && relocations != nullptr)
        for (const FrameRelocation& relocation : relocations->All())
            FollowThrough(world, relocation, now, duration);

    BodiesDrawnLeaning.clear();
    for (RightedBody& body : Bodies)
        WriteLean(world, body, now, duration);
    DropThoseNotRighting(world);
}

void PresentationLeans::DropThoseNotRighting(const World& world)
{
    std::erase_if(Bodies, [&](const RightedBody& body) { return !IsRighting(world, body.Entity); });
}

void PresentationLeans::WriteLean(World& world, RightedBody& body, const PresentationTime& now, double duration)
{
    WorldTransformHistory& history = *world.TryGet<WorldTransformHistory>(body.Entity);
    if (duration <= 0.0 || IsDrawnPastAJumpNotFollowed(world, body.Entity, history, body.Serial))
    {
        EndRighting(history);
        return;
    }
    const std::uint32_t drawnSerial = PlacedSampleOf(world, body.Entity, now.Alpha).Serial;
    history.Lean = body.Follower.Ease(now.SimulationSeconds, duration, drawnSerial, kPlacedAsBefore).Lean;
    if (!history.Lean.IsSettled())
        BodiesDrawnLeaning.push_back(body.Entity);
    if (!body.Follower.IsLeaning())
        EndRighting(history);
}

void PresentationLeans::FollowThrough(World& world, const FrameRelocation& relocation, const PresentationTime& now,
                                      double duration)
{
    RightedBody* body = BodyFor(world, relocation);
    if (body == nullptr)
        return;
    const std::uint32_t drawnSerial = PlacedSampleOf(world, body->Entity, now.Alpha).Serial;
    body->Serial = relocation.Serial;
    if (!body->Follower.QueueCrossing(TimedCrossingOf(relocation, now.DeltaSeconds), kBodysOwnPose, duration,
                                      drawnSerial))
        ++RefusedInAll;
}

PresentationLeans::RightedBody* PresentationLeans::BodyFor(World& world, const FrameRelocation& relocation)
{
    const auto followed = std::ranges::find(Bodies, relocation.Entity, &RightedBody::Entity);
    if (followed != Bodies.end())
        return &*followed;
    if (!WasKeptStandingThroughTiltedLink(relocation) || !world.IsAlive(relocation.Entity)
        || !world.HasComponent<WorldTransformHistory>(relocation.Entity))
        return nullptr;
    if (Bodies.size() == kMostBodies)
    {
        ++RefusedInAll;
        return nullptr;
    }
    world.TryGet<WorldTransformHistory>(relocation.Entity)->Stance = DrawnStance::Righting;
    return &Bodies.emplace_back(RightedBody{ .Entity = relocation.Entity, .Follower = {} });
}

void PresentationLeans::ReportRefusals(Logger& log)
{
    const RepeatedFailureLog::Report overload =
        Overload.EndPeriod(RefusedInAll - std::exchange(RefusedWhenReported, RefusedInAll));
    if (overload.Started)
        log.Warn("More than {} bodies, or {} crossings of one, are turning upright after tilted links; the rest are "
                 "drawn upright at once",
                 kMostBodies, LeanFollower::kMostCrossings);
    if (overload.Ended)
        log.Warn("Bodies turning upright after tilted links are within the limit again after {} frames over it, {} "
                 "drawn upright at once",
                 overload.Ended->Periods, overload.Ended->Failures);
}

void AdvancePresentationLeans(World& world, const PresentationTime& now, double duration, Logger& log)
{
    PresentationLeans* leans = world.TryGetResource<PresentationLeans>();
    if (leans == nullptr)
    {
        if (!(duration > 0.0) || !AnyKeptStandingThroughTiltedLink(world))
            return;
        leans = &world.AddResource<PresentationLeans>();
    }
    leans->Advance(world, now, duration);
    leans->ReportRefusals(log);
}

void TakeLeansOffDescendants(World& world, const StoragePartitionSet& visible, double alpha)
{
    const PresentationLeans* leans = std::as_const(world).TryGetResource<PresentationLeans>();
    if (leans != nullptr && !leans->DrawnLeaning().empty())
        PropagateUprightBelow(world, visible, leans->DrawnLeaning(), alpha);
}
