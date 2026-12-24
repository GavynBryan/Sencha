#include <world/transform/PresentationLeans.h>

#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <time/FrameClock.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHierarchy.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/TransformPropagation.h>

#include <algorithm>
#include <iterator>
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

// What the first relocation of `relocations` moved.
std::span<const FrameRelocation> FirstGroupOf(std::span<const FrameRelocation> relocations)
{
    const auto next = std::ranges::find_if(relocations.subspan(1), [](const FrameRelocation& relocation) {
        return relocation.Entity == relocation.Root;
    });
    return { relocations.begin(), next };
}

bool AnyNeedsRighting(const World& world)
{
    const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
    return relocations != nullptr
        && (!relocations->Mirrored().empty()
            || std::ranges::any_of(relocations->All(),
                                   [](const FrameRelocation& relocation) { return NeedsRighting(relocation); }));
}

// `body`'s crossing as it was that of a part placed at `partOnBody`.
BodyCrossing CrossingOfPart(const BodyCrossing& body, const Transform3f& partOnBody)
{
    BodyCrossing part = body;
    const Vec3d fromBodyBefore = body.BodyRotationBefore.RotateVector(partOnBody.Position);
    part.BodyRotationBefore = body.BodyRotationBefore * partOnBody.Rotation;
    part.BodyShift = body.BodyTurn.RotateVector(fromBodyBefore) - body.MappingRotation.RotateVector(fromBodyBefore);
    return part;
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
    const FrameRelocations* relocations = std::as_const(world).TryGetResource<FrameRelocations>();
    // First, since the snap that draws a mirrored body past a crossing ended the righting it goes on from.
    if (relocations != nullptr)
        KeepLeansOfThoseCrossingAgain(world, relocations->Mirrored());
    // A snap, a rest and a history lost and added again all end the righting on the component.
    DropThoseNotRighting(world);
    if (duration > 0.0 && relocations != nullptr)
    {
        for (std::span<const FrameRelocation> left = relocations->All(); !left.empty();)
        {
            const std::span<const FrameRelocation> group = FirstGroupOf(left);
            FollowRelocated(world, group, now, duration);
            left = left.subspan(group.size());
        }
        for (const MirroredCrossing& crossing : relocations->Mirrored())
            FollowMirrored(world, crossing, now, duration);
    }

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

void PresentationLeans::FollowRelocated(World& world, std::span<const FrameRelocation> group,
                                        const PresentationTime& now, double duration)
{
    if (NeedsRighting(group.front()))
    {
        std::vector<EntityId> members(group.size());
        std::ranges::transform(group, members.begin(), &FrameRelocation::Entity);
        if (!FollowTogether(world, members))
            return;
    }
    for (const FrameRelocation& relocation : group)
        if (RightedBody* body = Followed(relocation.Entity))
            Queue(world, *body, relocation.Root, TimedCrossingOf(relocation, now.DeltaSeconds), now, duration);
}

void PresentationLeans::FollowMirrored(World& world, const MirroredCrossing& crossing, const PresentationTime& now,
                                       double duration)
{
    if (!world.IsAlive(crossing.Entity))
        return;
    const std::vector<EntityId> members = RootAndDescendants(world, std::span(&crossing.Entity, 1));
    if (!FollowTogether(world, members))
        return;
    const Transform3f placed = PlacedPoseOf(world, crossing.Entity, now.Alpha);
    const Transform3f bodyFromWorld = InverseRigidMapping({ placed.Position, placed.Rotation, Vec3d::One() });
    const TimedCrossing crossed = TimedCrossingOf(crossing, now.DeltaSeconds);
    for (const EntityId member : members)
    {
        RightedBody* body = Followed(member);
        if (body == nullptr)
            continue;
        TimedCrossing carried = crossed;
        if (member != crossing.Entity)
        {
            const Transform3f partOnBody = bodyFromWorld * PlacedPoseOf(world, member, now.Alpha);
            carried.Crossing = CrossingOfPart(crossed.Crossing, partOnBody);
            // A part's own serial is not always told with its body's.
            carried.Serial = RelocationSerialOf(world, member);
        }
        Queue(world, *body, crossing.Entity, carried, now, duration);
    }
}

void PresentationLeans::Queue(const World& world, RightedBody& body, EntityId root, const TimedCrossing& crossed,
                              const PresentationTime& now, double duration)
{
    const std::uint32_t drawnSerial = PlacedSampleOf(world, body.Entity, now.Alpha).Serial;
    body.Root = root;
    body.Serial = crossed.Serial;
    if (!body.Follower.QueueCrossing(crossed, kBodysOwnPose, duration, drawnSerial))
        ++RefusedInAll;
}

void PresentationLeans::KeepLeansOfThoseCrossingAgain(World& world, std::span<const MirroredCrossing> crossings)
{
    if (crossings.empty())
        return;
    for (const RightedBody& body : Bodies)
    {
        const RightedBody* root = Followed(body.Root);
        if (root == nullptr || !world.HasComponent<WorldTransformHistory>(body.Entity))
            continue;
        const bool crossesAgain = std::ranges::any_of(crossings, [&](const MirroredCrossing& next) {
            return next.Entity == root->Entity && next.Serial == root->Serial + 1;
        });
        if (crossesAgain)
            world.TryGet<WorldTransformHistory>(body.Entity)->Stance = DrawnStance::Righting;
    }
}

PresentationLeans::RightedBody* PresentationLeans::Followed(EntityId entity)
{
    const auto followed = std::ranges::find(Bodies, entity, &RightedBody::Entity);
    return followed != Bodies.end() ? &*followed : nullptr;
}

bool PresentationLeans::FollowTogether(World& world, std::span<const EntityId> members)
{
    std::vector<EntityId> drawn;
    std::ranges::copy_if(members, std::back_inserter(drawn),
                         [&](EntityId member) { return world.HasComponent<WorldTransformHistory>(member); });
    const auto toStart = std::ranges::count_if(drawn, [&](EntityId member) { return Followed(member) == nullptr; });
    if (Bodies.size() + static_cast<std::size_t>(toStart) > kMostBodies)
    {
        for (const EntityId member : drawn)
            EndRighting(*world.TryGet<WorldTransformHistory>(member));
        DropThoseNotRighting(world);
        RefusedInAll += drawn.size();
        return false;
    }
    for (const EntityId member : drawn)
    {
        if (Followed(member) != nullptr)
            continue;
        world.TryGet<WorldTransformHistory>(member)->Stance = DrawnStance::Righting;
        Bodies.push_back(RightedBody{ .Entity = member, .Root = members.front(), .Follower = {} });
    }
    return true;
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
        if (!(duration > 0.0) || !AnyNeedsRighting(world))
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
