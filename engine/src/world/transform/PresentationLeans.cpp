#include <world/transform/PresentationLeans.h>

#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <time/FrameClock.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/TransformPropagation.h>

#include <algorithm>
#include <utility>

namespace
{
bool IsRighting(const World& world, EntityId entity)
{
    const WorldTransformHistory* history =
        world.IsAlive(entity) ? world.TryGetIfRegistered<WorldTransformHistory>(entity) : nullptr;
    return history != nullptr && history->Stance == DrawnStance::Righting;
}

// A body carried whole, as a crate is, has nothing to come upright from.
bool StoodUpInCrossing(const FrameRelocation& relocation)
{
    return relocation.PoseMapping.Rotation != relocation.Mapping.Rotation
        && !KeepsWorldUp(relocation.Mapping.Rotation);
}

bool AnyStoodUp(const World& world)
{
    const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
    return relocations != nullptr && std::ranges::any_of(relocations->All(), StoodUpInCrossing);
}
} // namespace

void PresentationLeans::Advance(World& world, const PresentationTime& now, double duration)
{
    // A snap, a rest and a history lost and added again all end the righting on the component.
    std::erase_if(Bodies, [&](const RightedBody& body) { return !IsRighting(world, body.Entity); });
    const FrameRelocations* relocations = std::as_const(world).TryGetResource<FrameRelocations>();
    if (duration > 0.0 && relocations != nullptr)
        for (const FrameRelocation& relocation : relocations->All())
            FollowThrough(world, relocation, now, duration);

    Leaning_.clear();
    for (std::size_t index = 0; index < Bodies.size();)
    {
        if (Ease(world, Bodies[index], now, duration))
        {
            ++index;
            continue;
        }
        Bodies[index] = Bodies.back();
        Bodies.pop_back();
    }
}

bool PresentationLeans::Ease(World& world, RightedBody& body, const PresentationTime& now, double duration)
{
    WorldTransformHistory& history = *world.TryGet<WorldTransformHistory>(body.Entity);
    // A jump after the last crossing followed leaves the lean behind.
    const bool jumped = !SnapsAtNextCapture(history) && RelocationSerialOf(world, body.Entity) != body.Serial;
    if (duration <= 0.0 || jumped)
    {
        EndRighting(history);
        return false;
    }
    const std::uint32_t drawnSerial = SettledPresentationSampleOf(world, body.Entity, now.Alpha).Serial;
    history.Lean = body.Follower.Ease(now.SimulationSeconds, duration, drawnSerial, Quatf::Identity()).Lean;
    if (!history.Lean.IsSettled())
        Leaning_.push_back(body.Entity);
    if (body.Follower.IsLeaning())
        return true;
    EndRighting(history);
    return false;
}

void PresentationLeans::FollowThrough(World& world, const FrameRelocation& relocation, const PresentationTime& now,
                                      double duration)
{
    RightedBody* body = BodyFor(world, relocation);
    if (body == nullptr)
        return;
    const std::uint32_t drawnSerial = SettledPresentationSampleOf(world, body->Entity, now.Alpha).Serial;
    body->Serial = relocation.Serial;
    if (!body->Follower.QueueCrossing(TimedCrossingOf(relocation, now.DeltaSeconds), Transform3f::Identity(), duration,
                                      drawnSerial))
        Refuse();
}

PresentationLeans::RightedBody* PresentationLeans::BodyFor(World& world, const FrameRelocation& relocation)
{
    const auto followed = std::ranges::find(Bodies, relocation.Entity, &RightedBody::Entity);
    if (followed != Bodies.end())
        return &*followed;
    if (!StoodUpInCrossing(relocation) || !world.IsAlive(relocation.Entity)
        || !world.IsRegistered<WorldTransformHistory>())
        return nullptr;
    WorldTransformHistory* history = world.TryGet<WorldTransformHistory>(relocation.Entity);
    if (history == nullptr)
        return nullptr;
    if (Bodies.size() == kMostBodies)
    {
        Refuse();
        return nullptr;
    }
    history->Stance = DrawnStance::Righting;
    return &Bodies.emplace_back(RightedBody{ .Entity = relocation.Entity, .Follower = {} });
}

void PresentationLeans::Refuse()
{
    ++Refused_;
    ++RefusedSinceReport;
}

void PresentationLeans::ReportRefusals(Logger& log)
{
    const RepeatedFailureLog::Report overload = Overload.EndPeriod(std::exchange(RefusedSinceReport, 0));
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
        if (!(duration > 0.0) || !AnyStoodUp(world))
            return;
        leans = &world.AddResource<PresentationLeans>();
    }
    leans->Advance(world, now, duration);
    leans->ReportRefusals(log);
}

void TakeLeansOffDescendants(World& world, const StoragePartitionSet& visible, double alpha)
{
    const PresentationLeans* leans = std::as_const(world).TryGetResource<PresentationLeans>();
    if (leans != nullptr && !leans->Leaning().empty())
        PropagateUprightBelow(world, visible, leans->Leaning(), alpha);
}
