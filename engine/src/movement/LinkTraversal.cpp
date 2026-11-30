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

    CrossingContact ContactAt(const ApertureFrame& frame, const Vec3d& from, const Capsule& capsule, float margin,
                              std::optional<ApertureCrossing>* crossing)
    {
        std::optional<ApertureCrossing> passed = CentrePasses(frame, from, capsule.Centre, capsule.Radius);
        if (passed)
        {
            if (crossing != nullptr)
                *crossing = passed;
            return CrossingContact::CentrePassed;
        }
        return Touches(frame, capsule, margin) ? CrossingContact::Touching : CrossingContact::Apart;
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
        CrossingContact Contact = CrossingContact::Apart;
        std::optional<ApertureCrossing> Crossing{};
    };

    // Earliest passed centre first, then the lowest link id the capsule touches;
    // links are in id order and side A is tried first, so only a strictly better
    // candidate replaces the one held.
    Candidate ChooseCandidate(const ResolvedLinks& links, const Vec3d& from, const Capsule& capsule)
    {
        Candidate best;
        const auto consider = [&](const LinkEnd& end) {
            if (!end.Participation.Physics)
                return;
            std::optional<ApertureCrossing> crossing;
            const CrossingContact contact = ContactAt(*end.Frame, from, capsule, 0.0f, &crossing);
            if (contact == CrossingContact::Apart)
                return;
            const bool better = best.Contact == CrossingContact::Apart
                || (contact == CrossingContact::CentrePassed && best.Contact != CrossingContact::CentrePassed)
                || (contact == CrossingContact::CentrePassed && crossing->Fraction < best.Crossing->Fraction);
            if (better)
                best = Candidate{ .End = end, .Contact = contact, .Crossing = crossing };
        };
        std::span<const ResolvedLink> active = links.Active();
        std::span<const WaitingLinkEnd> waiting = links.Waiting();
        std::size_t a = 0;
        std::size_t w = 0;
        while (a < active.size() || w < waiting.size())
        {
            if (w == waiting.size() || (a < active.size() && active[a].Id.Value <= waiting[w].Id.Value))
            {
                consider(EndOf(active[a], DockSide::A));
                consider(EndOf(active[a], DockSide::B));
                ++a;
            }
            else
            {
                const WaitingLinkEnd& end = waiting[w++];
                consider(LinkEnd{ .Id = end.Id, .Side = end.Side, .Frame = &end.Frame, .Participation = end.Participation });
            }
        }
        return best;
    }

    bool RemainderEntersAnother(const ResolvedLinks& links, const LinkEnd& exit, const Vec3d& from, const Vec3d& to,
                                float radius)
    {
        for (const ResolvedLink& link : links.Active())
            for (const DockSide side : { DockSide::A, DockSide::B })
            {
                if (link.Id == exit.Id && side == exit.Side)
                    continue;
                if (CentrePasses(side == DockSide::A ? link.FrameA : link.FrameB, from, to, radius))
                    return true;
            }
        return false;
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
        }
    }

    // True when it relocated; otherwise the caller holds the character.
    bool Commit(World& world, CharacterMoverPool* movers, EntityId entity, const LinkEnd& entered,
                const ApertureCrossing& crossing, const Capsule& capsule, SweepSpan span, LinkCrossings& log,
                const ResolvedLinks& links)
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
        Vec3d centre = mapping.TransformPoint(capsule.Centre);
        const float ahead = ApertureSignedDistance(*exit.Frame, centre);
        if (ahead < ApertureTolerance::ExitSeparation)
        {
            centre = centre + exit.Frame->Normal * (ApertureTolerance::ExitSeparation - ahead);
            PlaceCharacterCentre(world, movers, entity, centre, CharacterPlacement::Continuous);
        }
        SetCrossing(world, entity,
                    LinkCrossing{ .Link = link.Id, .Entered = entered.Side, .Phase = CrossingPhase::Committed });
        if (RemainderEntersAnother(links, exit, mapping.TransformPoint(crossing.Point), centre, capsule.Radius))
            ++log.Stats.DeferredSecondCrossings;
        Record(log, LinkCrossingEvent{ .Kind = LinkCrossingEventKind::Committed,
                                       .Entity = entity,
                                       .Link = link.Id,
                                       .Entered = entered.Side,
                                       .Destination = exitSide == DockSide::A ? link.ZoneA : link.ZoneB,
                                       .Centre = centre });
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

CrossingStep StepCrossingPhase(CrossingPhase phase, CrossingContact contact, bool traversable)
{
    switch (phase)
    {
    case CrossingPhase::Clear:
    case CrossingPhase::Overlapping:
        switch (contact)
        {
        case CrossingContact::Apart: return { CrossingPhase::Clear, CrossingAction::None };
        case CrossingContact::Touching: return { CrossingPhase::Overlapping, CrossingAction::None };
        case CrossingContact::CentrePassed:
            return traversable ? CrossingStep{ CrossingPhase::Committed, CrossingAction::Commit }
                               : CrossingStep{ CrossingPhase::Overlapping, CrossingAction::Hold };
        }
        break;
    case CrossingPhase::Committed:
        switch (contact)
        {
        case CrossingContact::Apart: return { CrossingPhase::Clear, CrossingAction::None };
        case CrossingContact::Touching: return { CrossingPhase::Committed, CrossingAction::None };
        case CrossingContact::CentrePassed: return { CrossingPhase::Committed, CrossingAction::Hold };
        }
        break;
    }
    return { CrossingPhase::Clear, CrossingAction::None };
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
    const LinkCrossing before = *held;

    Candidate judged;
    if (before.Phase == CrossingPhase::Clear)
    {
        judged = ChooseCandidate(*links, from, capsule);
        if (judged.Contact == CrossingContact::Apart)
            return;
    }
    else
    {
        const DockSide at = before.Phase == CrossingPhase::Committed ? Other(before.Entered) : before.Entered;
        const std::optional<LinkEnd> end = FindEnd(*links, before.Link, at);
        if (!end)
        {
            SetCrossing(world, entity, LinkCrossing{});
            Record(log, LinkCrossingEvent{ .Kind = LinkCrossingEventKind::Abandoned,
                                           .Entity = entity,
                                           .Link = before.Link,
                                           .Entered = before.Entered });
            return;
        }
        judged.End = *end;
        judged.Contact =
            ContactAt(*end->Frame, from, capsule, ApertureTolerance::ClearHysteresis, &judged.Crossing);
    }

    const bool entering = before.Phase != CrossingPhase::Committed;
    LinkCrossingRefusal refusal = LinkCrossingRefusal::None;
    if (judged.Contact == CrossingContact::CentrePassed)
        refusal = entering ? Traversability(world, entity, judged.End) : LinkCrossingRefusal::ReverseBeforeClear;
    const CrossingStep step = StepCrossingPhase(before.Phase, judged.Contact, refusal == LinkCrossingRefusal::None);

    if (step.Action == CrossingAction::Commit
        && Commit(world, movers, entity, judged.End, *judged.Crossing, capsule, span, log, *links))
        return;
    if (step.Action == CrossingAction::Commit)
        refusal = LinkCrossingRefusal::RelocationRefused;

    const DockSide entered = entering ? judged.End.Side : before.Entered;
    const CrossingPhase next = step.Action == CrossingAction::Commit ? CrossingPhase::Overlapping : step.Next;
    if (before.Phase != next || before.Link != judged.End.Id || before.Entered != entered)
        SetCrossing(world, entity,
                    next == CrossingPhase::Clear
                        ? LinkCrossing{}
                        : LinkCrossing{ .Link = judged.End.Id, .Entered = entered, .Phase = next });

    const LinkCrossingEvent event{ .Entity = entity, .Link = judged.End.Id, .Entered = entered, .Refusal = refusal };
    if (step.Action != CrossingAction::None)
    {
        Hold(world, movers, entity, *judged.End.Frame, to);
        LinkCrossingEvent holding = event;
        holding.Kind = LinkCrossingEventKind::Held;
        Record(log, holding);
    }
    if (before.Phase == CrossingPhase::Clear && next == CrossingPhase::Overlapping)
    {
        LinkCrossingEvent began = event;
        began.Kind = LinkCrossingEventKind::OverlapBegan;
        Record(log, began);
    }
    else if (before.Phase != CrossingPhase::Clear && next == CrossingPhase::Clear)
    {
        LinkCrossingEvent ended = event;
        ended.Kind = before.Phase == CrossingPhase::Committed ? LinkCrossingEventKind::Cleared
                                                               : LinkCrossingEventKind::BackedOut;
        Record(log, ended);
    }
}
