#include <movement/LinkTraversal.h>

#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <movement/CharacterRoom.h>
#include <movement/LinkCrossingDecision.h>
#include <movement/LinkCrossingLog.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/LinkCrossing.h>
#include <physics/CharacterMoverPool.h>
#include <physics/CollisionShape.h>
#include <physics/LocalCollisionSets.h>
#include <physics/components/CharacterController.h>
#include <world/SimulationAuthority.h>
#include <world/WorldGravity.h>
#include <world/relocation/Relocation.h>
#include <zone/CrossingAdmission.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <optional>

namespace
{
    // Where a centre that passed comes out, in full: the decision reports only `Zone` and `Centre`.
    struct LinkArrival
    {
        Transform3f Mapping{};
        ZoneId Zone{};
        Vec3d Centre = Vec3d::Zero();
        // Whether `Centre` is not the swept centre carried through the link.
        bool Adjusted = false;
        // Where along the sweep the drawn pose, blended from its start to `Centre`, crosses the entry plane.
        float SweepFraction = 0.0f;
        bool StoppedAtSecondAperture = false;
    };

    // An aperture as one sweep sensed it: what the decision reads, and what applying it needs.
    struct SensedAperture
    {
        ResolvedLinkEnd End{};
        ApertureSight Sight{};
        std::optional<LinkArrival> Arrival{};
    };

    SensedAperture SensedAt(const ResolvedLinkEnd& end, ApertureContact contact)
    {
        return SensedAperture{ .End = end, .Sight = { .Link = end.Id, .Side = end.Side, .Contact = contact } };
    }

    // A character's capsule as one sweep left it, standing along `Up`.
    struct CapsuleSweep
    {
        const CharacterController& Shape;
        Vec3d From;
        Vec3d Centre;
        Vec3d Up;
    };

    bool Touches(const ApertureFrame& frame, const CapsuleSweep& sweep, float margin)
    {
        const Vec3d halfSegment = sweep.Up * CapsuleHalfSegment(sweep.Shape);
        const Vec3d bottom = sweep.Centre - halfSegment;
        const Vec3d top = sweep.Centre + halfSegment;
        const ApertureInterval support = CapsuleSupportInterval(frame, bottom, top, sweep.Shape.Radius);
        return support.Near <= margin && support.Far >= -margin
            && CapsuleOverlapsApertureRectangle(frame, bottom, top, sweep.Shape.Radius, margin);
    }

    // `held` is the phase of the crossing under way at this aperture, Clear when none is.
    // Only one that began in front may stand behind the plane: any other sweep that starts
    // there meets the back of the aperture, which is nothing.
    ApertureContact ContactWith(const ApertureFrame& frame, const CapsuleSweep& sweep, CrossingPhase held)
    {
        const float fit = CapsuleFitTolerance(sweep.Shape.Radius);
        if (CrossApertureFromFront(frame, sweep.From, sweep.Centre, fit))
            return ApertureContact::CentrePassed;
        if (!Touches(frame, sweep, held == CrossingPhase::Clear ? 0.0f : ApertureTolerance::ClearHysteresis))
            return ApertureContact::Apart;
        const bool beganInFront = held == CrossingPhase::Overlapping;
        const float ahead = ApertureSignedDistance(frame, sweep.Centre);
        if (!beganInFront && ahead < 0.0f
            && ApertureSignedDistance(frame, sweep.From) < -ApertureTolerance::PlaneSide)
            return ApertureContact::Apart;
        if (ahead >= -ApertureTolerance::PlaneSide)
            return ApertureContact::Touching;
        return beganInFront && InsideApertureRectangle(frame, ApertureCoordinates(frame, sweep.Centre), fit)
            ? ApertureContact::CentrePassed
            : ApertureContact::CentreBehind;
    }

    // Among the ends the crossing is not already at: the first the centre passed, else the
    // one with the most telling contact, the lowest link id of equals.
    SensedAperture FirstApertureMet(const ResolvedLinks& links, const LinkCrossing& crossing, const CapsuleSweep& sweep)
    {
        const auto accepted = [&](const ResolvedLinkEnd& end) {
            return end.Participation.Physics && !CrossingIsAt(crossing, end.Id, end.Side);
        };
        if (const std::optional<LinkEndCrossing> passed =
                FirstApertureCrossing(links.Active(), links.Waiting(), sweep.From, sweep.Centre,
                                      CapsuleFitTolerance(sweep.Shape.Radius), accepted))
            return SensedAt(passed->End, ApertureContact::CentrePassed);

        SensedAperture met;
        const float reach = sweep.Shape.Radius + CapsuleHalfSegment(sweep.Shape);
        ForEachLinkEnd(links.Active(), links.Waiting(), [&](const ResolvedLinkEnd& end) {
            if (!accepted(end))
                return;
            // A sweep that stays wholly on one side, beyond the capsule's reach, touches and passes nothing.
            const float start = ApertureSignedDistance(*end.Frame, sweep.From);
            const float finish = ApertureSignedDistance(*end.Frame, sweep.Centre);
            if (std::min(start, finish) > reach || std::max(start, finish) < -reach)
                return;
            const ApertureContact contact = ContactWith(*end.Frame, sweep, CrossingPhase::Clear);
            if (contact > met.Sight.Contact)
                met = SensedAt(end, contact);
        });
        return met;
    }

    // A crossing under way is judged at its own aperture, unless it only clears its exit
    // and the centre reaches the plane of another.
    SensedAperture ApertureJudged(const ResolvedLinks& links, const LinkCrossing& crossing, const CapsuleSweep& sweep)
    {
        if (crossing.Phase == CrossingPhase::Clear)
            return FirstApertureMet(links, crossing, sweep);
        const DockSide side = CrossingApertureSide(crossing);
        const std::optional<ResolvedLinkEnd> end = links.FindEnd(crossing.Link, side);
        if (!end)
            return SensedAt({ .Id = crossing.Link, .Side = side }, ApertureContact::Gone);
        SensedAperture own = SensedAt(*end, ContactWith(*end->Frame, sweep, crossing.Phase));
        if (crossing.Phase != CrossingPhase::Committed || CentreReachedPlane(own.Sight.Contact))
            return own;
        SensedAperture other = FirstApertureMet(links, crossing, sweep);
        return CentreReachedPlane(other.Sight.Contact) ? other : own;
    }

    // Where a centre that passed `entered` comes out: the swept centre carried through the link, moved to
    // at least ExitSeparation in front of the exit and stopped short of a second aperture the rest of the
    // sweep reaches. None while the zone past the end is not resident.
    std::optional<LinkArrival> ArrivalThrough(const ResolvedLinks& links, const ResolvedLinkEnd& entered,
                                              const CapsuleSweep& sweep)
    {
        if (entered.Link == nullptr)
            return std::nullopt;
        const ResolvedLink& link = *entered.Link;
        const ApertureFrame& entry = *entered.Frame;
        const ApertureFrame& exit = *EndOf(link, OtherSide(entered.Side)).Frame;
        LinkArrival arrival{ .Mapping = MappingFrom(link, entered.Side), .Zone = ExitZone(link, entered.Side) };
        const Vec3d carried = arrival.Mapping.TransformPoint(sweep.Centre);
        const float ahead = ApertureSignedDistance(exit, carried);
        arrival.Centre = carried + exit.Normal * std::max(0.0f, ApertureTolerance::ExitSeparation - ahead);

        // A crossing that began in front may find its centre already behind the plane.
        const ApertureCrossing crossed =
            CrossApertureFromFront(entry, sweep.From, sweep.Centre, CapsuleFitTolerance(sweep.Shape.Radius))
                .value_or(ApertureCrossing{
                    .Point = sweep.Centre + entry.Normal * -ApertureSignedDistance(entry, sweep.Centre) });
        if (const std::optional<LinkEndCrossing> second = NextApertureAfterExit(
                links, link.Id, entered.Side, arrival.Mapping.TransformPoint(crossed.Point), arrival.Centre))
        {
            arrival.Centre = second->Crossing.Point + second->End.Frame->Normal * ApertureTolerance::PlaneSide;
            arrival.StoppedAtSecondAperture = true;
        }

        arrival.Adjusted = arrival.Centre != carried;

        const float before = ApertureSignedDistance(entry, sweep.From);
        const float after = ApertureSignedDistance(exit, arrival.Centre);
        arrival.SweepFraction =
            before + after > 0.0f ? std::clamp(before / (before + after), 0.0f, 1.0f) : crossed.Fraction;
        return arrival;
    }

    SensedAperture SenseAperture(const ResolvedLinks& links, const LinkCrossing& crossing, const CapsuleSweep& sweep)
    {
        SensedAperture sensed = ApertureJudged(links, crossing, sweep);
        if (CentreReachedPlane(sensed.Sight.Contact))
            sensed.Sight.InFloor = ApertureFacesUp(*sensed.End.Frame, sweep.Up);
        if (sensed.Sight.Contact == ApertureContact::CentrePassed)
        {
            sensed.Arrival = ArrivalThrough(links, sensed.End, sweep);
            if (sensed.Arrival)
                sensed.Sight.Arrival = ArrivalPlace{ .Zone = sensed.Arrival->Zone, .Centre = sensed.Arrival->Centre };
        }
        return sensed;
    }

    // Whether the link takes a centre that reached its plane, and the capsule has room where it comes out.
    CrossingAdmission AdmitCharacter(const World& world, const CharacterMoverPool* movers, EntityId entity,
                                     const CharacterController& shape, const LinkCrossing& crossing,
                                     const SensedAperture& sensed)
    {
        const auto refused = [](CrossingRefusal why) { return CrossingAdmission{ .Refusal = why }; };
        if (!CentreReachedPlane(sensed.Sight.Contact) || ClearingItsExit(crossing, sensed.Sight))
            return {};
        // A machine that is not the authority keeps the answer the authority sent it.
        if (crossing.Refusal != CrossingRefusal::None && !IsSimulationAuthority(world))
            return refused(crossing.Refusal);
        const CrossingAdmission admitted = AdmitCrossing(world, entity, CrossingEndOf(sensed.End));
        if (admitted.Refusal != CrossingRefusal::None)
            return admitted;
        const std::optional<StaticCollisionSource> aroundExit =
            StaticCollisionAt(movers, sensed.End.Id, OtherSide(sensed.End.Side));
        if (!aroundExit)
            return refused(CrossingRefusal::NoLocalCollision);
        if (sensed.Arrival && movers != nullptr
            && !CharacterHasRoomAt(movers->Physics(), entity, shape, sensed.Arrival->Centre, *aroundExit))
            return refused(CrossingRefusal::ExitBlocked);
        return admitted;
    }

    // False, with nothing changed, when the relocation refused. A zone change the admission
    // names is left for the system that owns the RuntimeWorld.
    bool GoThrough(World& world, CharacterMoverPool* movers, EntityId entity, const ResolvedLinkEnd& entered,
                   const LinkArrival& arrival, const CrossingAdmission& admitted, SweepSpan span, LinkCrossings& log)
    {
        const RigidRelocation relocation{
            .Mapping = arrival.Mapping,
            .TickFraction = span.Begin + arrival.SweepFraction * (span.End - span.Begin),
        };
        if (RelocateThroughLink(world, entity, relocation, CrossingEndOf(entered), admitted).Outcome
            != RelocationOutcome::Relocated)
            return false;
        if (admitted.Transfer)
            log.Transfers.push_back(ZoneTransfer{ entity, *admitted.Transfer });
        if (arrival.StoppedAtSecondAperture)
            log.CountLive(&LinkTraversalStats::DeferredSecondCrossings);
        if (arrival.Adjusted)
            PlaceCharacterCentre(world, movers, entity, arrival.Centre, CharacterPlacement::Continuous);
        return true;
    }

    void HoldInFront(World& world, CharacterMoverPool* movers, EntityId entity, const ApertureFrame& frame,
                     const Vec3d& centre)
    {
        const float ahead = ApertureSignedDistance(frame, centre);
        PlaceCharacterCentre(world, movers, entity, centre + frame.Normal * (ApertureTolerance::PlaneSide - ahead),
                             CharacterPlacement::Continuous);
        if (KinematicState* motion = world.TryGet<KinematicState>(entity))
        {
            const float into = motion->Velocity.Dot(frame.Normal);
            if (into < 0.0f)
                motion->Velocity = motion->Velocity - frame.Normal * into;
        }
    }

    // False when no side of the aperture's rim has room.
    bool PutOnRim(World& world, CharacterMoverPool* movers, EntityId entity, const CapsuleSweep& sweep,
                  const ResolvedLinkEnd& end, LinkCrossings& log)
    {
        if (movers == nullptr)
            return false;
        const std::optional<Vec3d> rim = NearestRoomOnRim(
            movers->Physics(), entity, sweep.Shape, *end.Frame, sweep.Up, sweep.Centre,
            StaticCollisionAt(movers, end.Id, end.Side).value_or(StaticCollisionSource{}));
        if (!rim)
            return false;
        PlaceCharacterCentre(world, movers, entity, *rim, CharacterPlacement::Continuous);
        if (KinematicState* motion = world.TryGet<KinematicState>(entity))
            motion->Velocity = Vec3d::Zero();
        log.CountLive(&LinkTraversalStats::PutOnRim);
        return true;
    }

    void KeepOut(World& world, CharacterMoverPool* movers, EntityId entity, const CapsuleSweep& sweep,
                 const ResolvedLinkEnd& end, CrossingAction action, LinkCrossings& log)
    {
        switch (action)
        {
        case CrossingAction::None:
        case CrossingAction::GoThrough: break;
        case CrossingAction::HoldInFront: HoldInFront(world, movers, entity, *end.Frame, sweep.Centre); break;
        case CrossingAction::PutOnRimElseLeave: (void)PutOnRim(world, movers, entity, sweep, end, log); break;
        case CrossingAction::PutOnRimElseHoldInFront:
            if (!PutOnRim(world, movers, entity, sweep, end, log))
                HoldInFront(world, movers, entity, *end.Frame, sweep.Centre);
            break;
        }
    }
}

bool ApertureClosedTo(const World& world, EntityId character, LocalCollisionKey aperture)
{
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    const ResolvedLink* link = links != nullptr ? links->Find(aperture.Link) : nullptr;
    return link != nullptr
        && CrossingRefusalEverywhere(world, character, CrossingEndOf(EndOf(*link, aperture.Side)))
        != CrossingRefusal::None;
}

std::optional<StaticCollisionSource> StaticCollisionAt(const CharacterMoverPool* movers, LinkId link, DockSide side)
{
    const LocalCollisionSets* sets = movers != nullptr ? movers->LocalCollision() : nullptr;
    if (sets == nullptr)
        return StaticCollisionSource{};
    return sets->Find(LocalCollisionKey{ link, side });
}

void AdvanceLinkCrossing(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& from,
                         const Vec3d& to, SweepSpan span)
{
    const World& reader = world;
    const ResolvedLinks* links = reader.TryGetResource<ResolvedLinks>();
    const LinkCrossing* held = reader.TryGetIfRegistered<LinkCrossing>(entity);
    const CharacterController* shape = reader.TryGetIfRegistered<CharacterController>(entity);
    if (links == nullptr || held == nullptr || shape == nullptr)
        return;

    const LinkCrossing crossing = *held;
    const CapsuleSweep sweep{ .Shape = *shape, .From = from, .Centre = to, .Up = GravityOf(world).Up };
    const SensedAperture sensed = SenseAperture(*links, crossing, sweep);
    if (crossing.Phase == CrossingPhase::Clear && sensed.Sight.Contact == ApertureContact::Apart)
        return;

    LinkCrossings& log = EnsureLinkCrossings(world);
    const CrossingAdmission admitted = AdmitCharacter(world, movers, entity, *shape, crossing, sensed);
    CrossingDecision decision = DecideLinkCrossing(crossing, sensed.Sight, admitted.Refusal);
    if (decision.Action == CrossingAction::GoThrough
        && !GoThrough(world, movers, entity, sensed.End, *sensed.Arrival, admitted, span, log))
        decision = DecideLinkCrossing(crossing, sensed.Sight, CrossingRefusal::RelocationRefused);

    // Relocating reset the crossing component, so going through writes even when `Next` equals what was read.
    if (decision.Next != crossing || decision.Action == CrossingAction::GoThrough)
        if (LinkCrossing* state = world.TryGet<LinkCrossing>(entity))
            *state = decision.Next;

    KeepOut(world, movers, entity, sweep, sensed.End, decision.Action, log);

    for (LinkCrossingEvent event : decision.Events())
    {
        event.Entity = entity;
        RecordLinkCrossing(log, event);
    }
}
