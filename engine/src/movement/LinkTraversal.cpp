#include <movement/LinkTraversal.h>

#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/components/CharacterFacts.h>
#include <physics/CharacterMoverPool.h>
#include <physics/components/CharacterController.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdMint.h>
#include <world/relocation/Relocation.h>
#include <zone/KeptWithZone.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace
{
    struct Capsule
    {
        Vec3d Centre = Vec3d::Zero();
        float Radius = 0.0f;
        float HalfSegment = 0.0f;

        [[nodiscard]] Vec3d Bottom() const { return Centre - Vec3d::Up() * HalfSegment; }
        [[nodiscard]] Vec3d Top() const { return Centre + Vec3d::Up() * HalfSegment; }
    };

    // One aperture of a link as a traveller meets it.
    struct LinkEnd
    {
        LinkId Id{};
        DockSide Side = DockSide::A;
        const ApertureFrame* Frame = nullptr;
        ZoneParticipation Participation{};
        // Null for the resident end of a link still waiting on its other zone.
        const ResolvedLink* Link = nullptr;
    };

    DockSide Other(DockSide side) { return side == DockSide::A ? DockSide::B : DockSide::A; }

    LinkEnd EndOf(const ResolvedLink& link, DockSide side)
    {
        return LinkEnd{ .Id = link.Id,
                        .Side = side,
                        .Frame = side == DockSide::A ? &link.FrameA : &link.FrameB,
                        .Participation = side == DockSide::A ? link.ParticipationA : link.ParticipationB,
                        .Link = &link };
    }

    std::optional<LinkEnd> FindEnd(const ResolvedLinks& links, LinkId id, DockSide side)
    {
        if (const ResolvedLink* link = links.Find(id))
            return EndOf(*link, side);
        if (const WaitingLinkEnd* waiting = links.FindWaiting(id); waiting != nullptr && waiting->Side == side)
            return LinkEnd{ .Id = id, .Side = side, .Frame = &waiting->Frame, .Participation = waiting->Participation };
        return std::nullopt;
    }

    float FitTolerance(float radius) { return -(radius + ApertureTolerance::CapsuleFit); }

    std::optional<ApertureCrossing> CentrePasses(const ApertureFrame& frame, const Vec3d& from, const Vec3d& to,
                                                 float radius)
    {
        std::optional<ApertureCrossing> crossing = CrossAperture(frame, from, to, FitTolerance(radius));
        if (crossing && crossing->Direction != ApertureCrossingDirection::FrontToBack)
            return std::nullopt;
        return crossing;
    }

    bool Touches(const ApertureFrame& frame, const Capsule& capsule, float margin)
    {
        const ApertureInterval support =
            CapsuleSupportInterval(frame, capsule.Bottom(), capsule.Top(), capsule.Radius);
        return support.Near <= margin && support.Far >= -margin
            && CapsuleOverlapsApertureRectangle(frame, capsule.Bottom(), capsule.Top(), capsule.Radius, margin);
    }

    struct Observation
    {
        CrossingInput Input = CrossingInput::Apart;
        std::optional<ApertureCrossing> Crossing{};
    };

    // A centre already behind the plane counts as passing it when it is inside
    // the rectangle the capsule fits and the crossing is known to have begun in front.
    Observation Observe(const ApertureFrame& frame, const Vec3d& from, const Capsule& capsule, float margin,
                        bool beganInFront)
    {
        if (std::optional<ApertureCrossing> passed = CentrePasses(frame, from, capsule.Centre, capsule.Radius))
            return Observation{ CrossingInput::CentrePassed, passed };
        if (!Touches(frame, capsule, margin))
            return Observation{};
        const float behind = -ApertureSignedDistance(frame, capsule.Centre);
        if (behind <= ApertureTolerance::PlaneSide)
            return Observation{ CrossingInput::Touching };
        const Vec2d coordinates = ApertureCoordinates(frame, capsule.Centre);
        if (beganInFront && InsideApertureRectangle(frame, coordinates, FitTolerance(capsule.Radius)))
            return Observation{ CrossingInput::CentrePassed,
                                ApertureCrossing{ .Fraction = 0.0f,
                                                  .Point = capsule.Centre + frame.Normal * behind,
                                                  .Coordinates = coordinates,
                                                  .Direction = ApertureCrossingDirection::FrontToBack } };
        return Observation{ CrossingInput::CentreBehind };
    }

    bool PersistentlyStored(const World& world, EntityId entity)
    {
        return world.GetEntityPartition(entity) == PersistentStoragePartition;
    }

    LinkCrossingRefusal Traversability(const World& world, EntityId entity, const LinkEnd& entered)
    {
        if (entered.Link == nullptr)
            return LinkCrossingRefusal::DestinationNotResident;
        const ResolvedLink& link = *entered.Link;
        if (!link.Upright)
            return LinkCrossingRefusal::NotUpright;
        const std::uint32_t direction = entered.Side == DockSide::A ? DockDirectionAToB : DockDirectionBToA;
        if ((link.Directions & direction) == 0)
            return LinkCrossingRefusal::Direction;
        const bool zoneOwned = !PersistentlyStored(world, entity);
        if (zoneOwned && HasAuthoredPersistentId(world, entity))
            return LinkCrossingRefusal::AuthoredZoneOwned;
        const ZoneParticipation& destination =
            entered.Side == DockSide::A ? link.ParticipationB : link.ParticipationA;
        if (!destination.Physics)
            return LinkCrossingRefusal::DestinationNoPhysics;
        if (zoneOwned && !destination.Logic)
            return LinkCrossingRefusal::DestinationNoLogic;
        return LinkCrossingRefusal::None;
    }

    // Where a sweep that reached `to` stops so the centre stays in front of the plane.
    Vec3d HeldInFront(const ApertureFrame& frame, const Vec3d& to)
    {
        const float distance = ApertureSignedDistance(frame, to);
        return to + frame.Normal * (ApertureTolerance::PlaneSide - distance);
    }

    void Hold(World& world, CharacterMoverPool* movers, EntityId entity, const ApertureFrame& frame, const Vec3d& to)
    {
        PlaceCharacterCentre(world, movers, entity, HeldInFront(frame, to), CharacterPlacement::Continuous);
        if (KinematicState* motion = world.TryGet<KinematicState>(entity))
        {
            const float into = motion->Velocity.Dot(frame.Normal);
            if (into < 0.0f)
                motion->Velocity = motion->Velocity - frame.Normal * into;
        }
    }

    struct Candidate
    {
        LinkEnd End{};
        Observation Seen{};
    };

    int Rank(CrossingInput input)
    {
        switch (input)
        {
        case CrossingInput::CentrePassed: return 3;
        case CrossingInput::CentreBehind: return 2;
        case CrossingInput::Touching: return 1;
        default: return 0;
        }
    }

    template <typename Visit>
    void ForEachEnd(const ResolvedLinks& links, Visit&& visit)
    {
        std::span<const ResolvedLink> active = links.Active();
        std::span<const WaitingLinkEnd> waiting = links.Waiting();
        std::size_t a = 0;
        std::size_t w = 0;
        while (a < active.size() || w < waiting.size())
        {
            if (w == waiting.size() || (a < active.size() && active[a].Id.Value <= waiting[w].Id.Value))
            {
                visit(EndOf(active[a], DockSide::A));
                visit(EndOf(active[a], DockSide::B));
                ++a;
            }
            else
            {
                const WaitingLinkEnd& end = waiting[w++];
                visit(LinkEnd{ .Id = end.Id, .Side = end.Side, .Frame = &end.Frame, .Participation = end.Participation });
            }
        }
    }

    bool SameEnd(const LinkEnd& a, LinkId id, DockSide side) { return a.Id == id && a.Side == side; }

    // A passed centre first, earliest first; then a centre behind the plane; then
    // the lowest link id the capsule touches. Ends arrive in link id order, side A
    // first, so only a strictly better candidate replaces the one held.
    Candidate ChooseCandidate(const ResolvedLinks& links, const Vec3d& from, const Capsule& capsule,
                              const LinkEnd* excluded = nullptr)
    {
        Candidate best;
        const float reach = capsule.Radius + capsule.HalfSegment;
        ForEachEnd(links, [&](const LinkEnd& end) {
            if (!end.Participation.Physics || (excluded != nullptr && SameEnd(end, excluded->Id, excluded->Side)))
                return;
            // A sweep that stays wholly on one side, beyond the capsule's reach, touches and passes nothing.
            const float start = ApertureSignedDistance(*end.Frame, from);
            const float finish = ApertureSignedDistance(*end.Frame, capsule.Centre);
            if (std::min(start, finish) > reach || std::max(start, finish) < -reach)
                return;
            const Observation seen = Observe(*end.Frame, from, capsule, 0.0f, false);
            const int rank = Rank(seen.Input);
            const int held = Rank(best.Seen.Input);
            const bool better = rank > held
                || (rank == held && rank == Rank(CrossingInput::CentrePassed)
                    && seen.Crossing->Fraction < best.Seen.Crossing->Fraction);
            if (rank > 0 && better)
                best = Candidate{ .End = end, .Seen = seen };
        });
        return best;
    }

    // Where the earliest aperture other than `excluded` stops a centre moving from `from` to `to`.
    std::optional<std::pair<LinkEnd, ApertureCrossing>> FirstPassedBetween(const ResolvedLinks& links,
                                                                           const LinkEnd& excluded, const Vec3d& from,
                                                                           const Vec3d& to, float radius)
    {
        std::optional<std::pair<LinkEnd, ApertureCrossing>> first;
        ForEachEnd(links, [&](const LinkEnd& end) {
            if (SameEnd(end, excluded.Id, excluded.Side))
                return;
            const std::optional<ApertureCrossing> crossing = CentrePasses(*end.Frame, from, to, radius);
            if (crossing && (!first || crossing->Fraction < first->second.Fraction))
                first = std::pair{ end, *crossing };
        });
        return first;
    }

    void SetCrossing(World& world, EntityId entity, const LinkCrossing& value)
    {
        if (LinkCrossing* state = world.TryGet<LinkCrossing>(entity))
            *state = value;
    }

    void Record(LinkCrossings& log, const LinkCrossingEvent& event)
    {
        log.Events.push_back(event);
        LinkTraversalStats& stats = log.Stats;
        switch (event.Kind)
        {
        case LinkCrossingEventKind::OverlapBegan: ++stats.OverlapStarts; break;
        case LinkCrossingEventKind::Committed: ++stats.Commits; break;
        case LinkCrossingEventKind::BackedOut: ++stats.BackOuts; break;
        case LinkCrossingEventKind::Cleared: ++stats.Cleared; break;
        case LinkCrossingEventKind::Abandoned: ++stats.Abandoned; break;
        case LinkCrossingEventKind::Held: ++stats.Refusals[static_cast<std::size_t>(event.Refusal)]; break;
        case LinkCrossingEventKind::CentreBehind: ++stats.CentresBehind; break;
        }
    }

    // Relocates the character through the link and places it on the far side;
    // false when the relocation refused, having changed nothing.
    bool Commit(World& world, CharacterMoverPool* movers, EntityId entity, const LinkEnd& entered,
                const ApertureCrossing& crossing, const Capsule& capsule, SweepSpan span, LinkCrossings& log,
                const ResolvedLinks& links, Vec3d& placed)
    {
        const ResolvedLink& link = *entered.Link;
        const DockSide exitSide = Other(entered.Side);
        const Transform3f& mapping = entered.Side == DockSide::A ? link.AToB : link.BToA;
        const bool zoneOwned = !PersistentlyStored(world, entity);
        RigidRelocation relocation{
            .Mapping = mapping,
            .TickFraction = span.Begin + crossing.Fraction * (span.End - span.Begin),
        };
        if (zoneOwned)
            relocation.Partition = exitSide == DockSide::A ? link.PartitionA : link.PartitionB;
        if (RelocateEntity(world, entity, relocation).Outcome != RelocationOutcome::Relocated)
            return false;
        if (zoneOwned)
            (void)KeepWithZone(world, entity);

        const LinkEnd exit = EndOf(link, exitSide);
        const Vec3d carried = mapping.TransformPoint(capsule.Centre);
        Vec3d centre = carried;
        const float ahead = ApertureSignedDistance(*exit.Frame, centre);
        if (ahead < ApertureTolerance::ExitSeparation)
            centre = centre + exit.Frame->Normal * (ApertureTolerance::ExitSeparation - ahead);
        // One hop a tick: a remainder that reaches a second aperture stops in front of it.
        if (const auto second =
                FirstPassedBetween(links, exit, mapping.TransformPoint(crossing.Point), centre, capsule.Radius))
        {
            centre = second->second.Point + second->first.Frame->Normal * ApertureTolerance::PlaneSide;
            ++log.Stats.DeferredSecondCrossings;
        }
        if (centre != carried)
            PlaceCharacterCentre(world, movers, entity, centre, CharacterPlacement::Continuous);
        placed = centre;
        return true;
    }
}

const char* LinkCrossingRefusalName(LinkCrossingRefusal refusal)
{
    switch (refusal)
    {
    case LinkCrossingRefusal::None: return "none";
    case LinkCrossingRefusal::DestinationNotResident: return "destination not resident";
    case LinkCrossingRefusal::NotUpright: return "not upright";
    case LinkCrossingRefusal::Direction: return "one way";
    case LinkCrossingRefusal::DestinationNoPhysics: return "destination has no physics";
    case LinkCrossingRefusal::DestinationNoLogic: return "destination has no logic";
    case LinkCrossingRefusal::AuthoredZoneOwned: return "authored zone-owned entity";
    case LinkCrossingRefusal::ReverseBeforeClear: return "reverse before clearing";
    case LinkCrossingRefusal::RelocationRefused: return "relocation refused";
    case LinkCrossingRefusal::Count: break;
    }
    return "unknown";
}

CrossingStep StepCrossingPhase(CrossingPhase phase, CrossingInput input, bool traversable)
{
    switch (input)
    {
    case CrossingInput::LinkGone: return { CrossingPhase::Clear, CrossingAction::None };
    case CrossingInput::Relocated: return { CrossingPhase::Committed, CrossingAction::None };
    case CrossingInput::Apart: return { CrossingPhase::Clear, CrossingAction::None };
    default: break;
    }
    if (phase == CrossingPhase::Committed)
    {
        // Back through the exit before clearing it is held, whatever the link allows.
        if (input == CrossingInput::Touching)
            return { CrossingPhase::Committed, CrossingAction::None };
        return { CrossingPhase::Committed, CrossingAction::Hold };
    }
    switch (input)
    {
    case CrossingInput::Touching: return { CrossingPhase::Overlapping, CrossingAction::None };
    case CrossingInput::CentrePassed:
        return traversable ? CrossingStep{ phase, CrossingAction::Commit }
                           : CrossingStep{ CrossingPhase::Overlapping, CrossingAction::Hold };
    case CrossingInput::CentreBehind:
        return { CrossingPhase::Overlapping, traversable ? CrossingAction::None : CrossingAction::Hold };
    case CrossingInput::RelocationRefused: return { CrossingPhase::Overlapping, CrossingAction::Hold };
    default: break;
    }
    return { CrossingPhase::Clear, CrossingAction::None };
}

void EndLinkCrossing(LinkCrossing& crossing)
{
    crossing = LinkCrossing{ .Phase = StepCrossingPhase(crossing.Phase, CrossingInput::LinkGone, false).Next };
}

LinkCrossings& EnsureLinkCrossings(World& world)
{
    return world.HasResource<LinkCrossings>() ? world.GetResource<LinkCrossings>()
                                              : world.AddResource<LinkCrossings>();
}

void AdvanceLinkCrossing(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& from,
                         const Vec3d& to, SweepSpan span)
{
    const World& reader = world;
    const ResolvedLinks* links = reader.TryGetResource<ResolvedLinks>();
    const LinkCrossing* held = world.IsRegistered<LinkCrossing>() ? reader.TryGet<LinkCrossing>(entity) : nullptr;
    if (links == nullptr || held == nullptr
        || (links->Active().empty() && links->Waiting().empty() && held->Phase == CrossingPhase::Clear))
        return;
    const CharacterController* shape =
        world.IsRegistered<CharacterController>() ? reader.TryGet<CharacterController>(entity) : nullptr;
    if (shape == nullptr)
        return;
    const Capsule capsule{ .Centre = to,
                           .Radius = shape->Radius,
                           .HalfSegment = std::max(0.0f, shape->Height * 0.5f - shape->Radius) };
    LinkCrossings& log = EnsureLinkCrossings(world);
    LinkCrossing before = *held;
    const auto record = [&](LinkCrossingEventKind kind, LinkId link, DockSide entered, LinkCrossingRefusal refusal) {
        Record(log, LinkCrossingEvent{ .Kind = kind, .Entity = entity, .Link = link, .Entered = entered,
                                       .Refusal = refusal });
    };
    const auto end = [&](LinkCrossingEventKind kind) {
        LinkCrossing ended = before;
        EndLinkCrossing(ended);
        SetCrossing(world, entity, ended);
        record(kind, before.Link, before.Entered, LinkCrossingRefusal::None);
        before = ended;
    };

    Candidate judged;
    if (before.Phase != CrossingPhase::Clear)
    {
        const DockSide at = before.Phase == CrossingPhase::Committed ? Other(before.Entered) : before.Entered;
        const std::optional<LinkEnd> found = FindEnd(*links, before.Link, at);
        if (!found)
        {
            end(LinkCrossingEventKind::Abandoned);
            return;
        }
        judged.End = *found;
        judged.Seen = Observe(*found->Frame, from, capsule, ApertureTolerance::ClearHysteresis,
                              before.Phase == CrossingPhase::Overlapping);
        // Leaving the exit through another aperture ends this crossing for that one.
        if (before.Phase == CrossingPhase::Committed && judged.Seen.Input != CrossingInput::CentrePassed
            && judged.Seen.Input != CrossingInput::CentreBehind)
        {
            const Candidate other = ChooseCandidate(*links, from, capsule, &judged.End);
            if (other.Seen.Input == CrossingInput::CentrePassed || other.Seen.Input == CrossingInput::CentreBehind)
            {
                end(LinkCrossingEventKind::Cleared);
                judged = other;
            }
        }
    }
    else
        judged = ChooseCandidate(*links, from, capsule);
    if (judged.Seen.Input == CrossingInput::Apart && before.Phase == CrossingPhase::Clear)
        return;

    const bool entering = before.Phase != CrossingPhase::Committed;
    const bool atPlane =
        judged.Seen.Input == CrossingInput::CentrePassed || judged.Seen.Input == CrossingInput::CentreBehind;
    LinkCrossingRefusal refusal = LinkCrossingRefusal::None;
    if (atPlane)
        refusal = entering ? Traversability(world, entity, judged.End) : LinkCrossingRefusal::ReverseBeforeClear;
    if (judged.Seen.Input == CrossingInput::CentreBehind && entering)
        record(LinkCrossingEventKind::CentreBehind, judged.End.Id, judged.End.Side, refusal);
    CrossingStep step = StepCrossingPhase(before.Phase, judged.Seen.Input, refusal == LinkCrossingRefusal::None);

    Vec3d centre = to;
    if (step.Action == CrossingAction::Commit)
    {
        const bool relocated =
            Commit(world, movers, entity, judged.End, *judged.Seen.Crossing, capsule, span, log, *links, centre);
        if (!relocated)
            refusal = LinkCrossingRefusal::RelocationRefused;
        step = StepCrossingPhase(before.Phase,
                                 relocated ? CrossingInput::Relocated : CrossingInput::RelocationRefused, false);
    }

    const DockSide entered = entering ? judged.End.Side : before.Entered;
    const LinkCrossing next = step.Next == CrossingPhase::Clear
        ? LinkCrossing{}
        : LinkCrossing{ .Link = judged.End.Id, .Entered = entered, .Phase = step.Next };
    // The relocation ended the crossing it found, so a commit always writes.
    if (step.Next == CrossingPhase::Committed || before.Phase != next.Phase || before.Link != next.Link
        || before.Entered != next.Entered)
        SetCrossing(world, entity, next);

    if (step.Next == CrossingPhase::Committed && before.Phase != CrossingPhase::Committed)
    {
        const ResolvedLink& link = *judged.End.Link;
        Record(log, LinkCrossingEvent{ .Kind = LinkCrossingEventKind::Committed,
                                       .Entity = entity,
                                       .Link = link.Id,
                                       .Entered = entered,
                                       .Destination = entered == DockSide::A ? link.ZoneB : link.ZoneA,
                                       .Centre = centre });
        return;
    }
    if (step.Action == CrossingAction::Hold)
    {
        Hold(world, movers, entity, *judged.End.Frame, to);
        record(LinkCrossingEventKind::Held, judged.End.Id, entered, refusal);
    }
    if (before.Phase == CrossingPhase::Clear && step.Next == CrossingPhase::Overlapping)
        record(LinkCrossingEventKind::OverlapBegan, judged.End.Id, entered, refusal);
    else if (before.Phase != CrossingPhase::Clear && step.Next == CrossingPhase::Clear)
        record(before.Phase == CrossingPhase::Committed ? LinkCrossingEventKind::Cleared
                                                        : LinkCrossingEventKind::BackedOut,
               before.Link, before.Entered, LinkCrossingRefusal::None);
}
