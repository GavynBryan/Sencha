#include <movement/LinkTraversal.h>

#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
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
    ApertureSight FirstApertureMet(const ResolvedLinks& links, const LinkCrossing& crossing, const CapsuleSweep& sweep)
    {
        const auto accepted = [&](const ResolvedLinkEnd& end) {
            return end.Participation.Physics && !CrossingIsAt(crossing, end.Id, end.Side);
        };
        if (const std::optional<LinkEndCrossing> passed =
                FirstApertureCrossing(links.Active(), links.Waiting(), sweep.From, sweep.Centre,
                                      CapsuleFitTolerance(sweep.Shape.Radius), accepted))
            return ApertureSight{ .End = passed->End, .Contact = ApertureContact::CentrePassed };

        ApertureSight met;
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
            if (contact > met.Contact)
                met = ApertureSight{ .End = end, .Contact = contact };
        });
        return met;
    }

    // A crossing under way is judged at its own aperture, unless it only clears its exit
    // and the centre reaches the plane of another.
    ApertureSight ApertureJudged(const ResolvedLinks& links, const LinkCrossing& crossing, const CapsuleSweep& sweep)
    {
        if (crossing.Phase == CrossingPhase::Clear)
            return FirstApertureMet(links, crossing, sweep);
        const DockSide side = CrossingApertureSide(crossing);
        const std::optional<ResolvedLinkEnd> end = links.FindEnd(crossing.Link, side);
        if (!end)
            return ApertureSight{ .End = { .Id = crossing.Link, .Side = side }, .Contact = ApertureContact::Gone };
        const ApertureSight own{ .End = *end, .Contact = ContactWith(*end->Frame, sweep, crossing.Phase) };
        if (crossing.Phase != CrossingPhase::Committed || CentreReachedPlane(own.Contact))
            return own;
        const ApertureSight other = FirstApertureMet(links, crossing, sweep);
        return CentreReachedPlane(other.Contact) ? other : own;
    }

    // Everything past the plane is carried through. The centre stands at least ExitSeparation in
    // front of the exit, and short of a second aperture the rest of the sweep reaches.
    std::optional<LinkArrival> ArrivalThrough(const ResolvedLinks& links, const ResolvedLinkEnd& entered,
                                              const CapsuleSweep& sweep)
    {
        if (entered.Link == nullptr)
            return std::nullopt;
        const ResolvedLink& link = *entered.Link;
        const ApertureFrame& entry = *entered.Frame;
        const ApertureFrame& exit = *EndOf(link, OtherSide(entered.Side)).Frame;
        LinkArrival arrival{ .Mapping = MappingFrom(link, entered.Side), .Zone = ExitZone(link, entered.Side) };
        arrival.Carried = arrival.Mapping.TransformPoint(sweep.Centre);
        const float ahead = ApertureSignedDistance(exit, arrival.Carried);
        arrival.Centre = arrival.Carried + exit.Normal * std::max(0.0f, ApertureTolerance::ExitSeparation - ahead);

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

        const float before = ApertureSignedDistance(entry, sweep.From);
        const float after = ApertureSignedDistance(exit, arrival.Centre);
        arrival.SweepFraction =
            before + after > 0.0f ? std::clamp(before / (before + after), 0.0f, 1.0f) : crossed.Fraction;
        return arrival;
    }

    ApertureSight SenseAperture(const ResolvedLinks& links, const LinkCrossing& crossing, const CapsuleSweep& sweep)
    {
        ApertureSight seen = ApertureJudged(links, crossing, sweep);
        if (CentreReachedPlane(seen.Contact))
            seen.InFloor = ApertureFacesUp(*seen.End.Frame, sweep.Up);
        if (seen.Contact == ApertureContact::CentrePassed)
            seen.Arrival = ArrivalThrough(links, seen.End, sweep);
        return seen;
    }

    // Whether the link takes a centre that reached its plane, and the capsule has room where it comes out.
    CrossingAdmission AdmitCharacter(const World& world, const CharacterMoverPool* movers, EntityId entity,
                                     const CharacterController& shape, const LinkCrossing& crossing,
                                     const ApertureSight& seen)
    {
        const auto refused = [](CrossingRefusal why) { return CrossingAdmission{ .Refusal = why }; };
        if (!CentreReachedPlane(seen.Contact))
            return {};
        // A machine that is not the authority keeps the answer the authority sent it.
        if (crossing.Refusal != CrossingRefusal::None && !IsSimulationAuthority(world))
            return refused(crossing.Refusal);
        const CrossingAdmission admitted = AdmitCrossing(world, entity, CrossingEndOf(seen.End));
        if (admitted.Refusal != CrossingRefusal::None)
            return admitted;
        const std::optional<StaticCollisionSource> aroundExit =
            StaticCollisionAt(movers, seen.End.Id, OtherSide(seen.End.Side));
        if (!aroundExit)
            return refused(CrossingRefusal::NoLocalCollision);
        if (seen.Arrival && movers != nullptr
            && !CharacterHasRoomAt(movers->Physics(), entity, shape, seen.Arrival->Centre, *aroundExit))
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
        if (arrival.Centre != arrival.Carried)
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

    // False when the aperture lies in no floor, or no side of its rim has room.
    bool PutOnRim(World& world, CharacterMoverPool* movers, EntityId entity, const CapsuleSweep& sweep,
                  const ApertureSight& seen, LinkCrossings& log)
    {
        if (!seen.InFloor || movers == nullptr)
            return false;
        const ResolvedLinkEnd& end = seen.End;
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
    const ApertureSight seen = SenseAperture(*links, crossing, sweep);
    if (crossing.Phase == CrossingPhase::Clear && seen.Contact == ApertureContact::Apart)
        return;

    LinkCrossings& log = EnsureLinkCrossings(world);
    const CrossingAdmission admitted = AdmitCharacter(world, movers, entity, *shape, crossing, seen);
    CrossingDecision decision = DecideLinkCrossing(crossing, seen, admitted.Refusal);
    if (decision.Action == CrossingAction::GoThrough
        && !GoThrough(world, movers, entity, seen.End, *seen.Arrival, admitted, span, log))
        decision = DecideLinkCrossing(crossing, seen, CrossingRefusal::RelocationRefused);

    // Relocating ended the crossing it found, so going through always writes.
    if (decision.Next != crossing || decision.Action == CrossingAction::GoThrough)
        if (LinkCrossing* state = world.TryGet<LinkCrossing>(entity))
            *state = decision.Next;

    if (decision.Action == CrossingAction::PutOnRim)
        (void)PutOnRim(world, movers, entity, sweep, seen, log);
    else if (decision.Action == CrossingAction::Hold && !PutOnRim(world, movers, entity, sweep, seen, log))
        HoldInFront(world, movers, entity, *seen.End.Frame, sweep.Centre);

    for (LinkCrossingEvent event : decision.Events())
    {
        event.Entity = entity;
        RecordLinkCrossing(log, event);
    }
}
