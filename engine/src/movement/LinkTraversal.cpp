#include <movement/LinkTraversal.h>

#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <math/MinimumRise.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/RigidMapping.h>
#include <math/geometry/3d/Transform3d.h>
#include <movement/CharacterRoom.h>
#include <movement/LinkCrossingDecision.h>
#include <movement/LinkCrossingLog.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/LinkCrossing.h>
#include <movement/components/MotionChannels.h>
#include <physics/CharacterMoverPool.h>
#include <physics/CollisionShape.h>
#include <physics/LocalCollisionSets.h>
#include <physics/components/CharacterController.h>
#include <world/SimulationAuthority.h>
#include <world/GravityFrame.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossingAdmission.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace
{
    // Where a centre that passed comes out, in full: the decision reports only `Zone` and `Centre`.
    struct LinkArrival
    {
        // What the link does to the character, but for when in the tick.
        RigidRelocation Relocation{};
        ZoneId Zone{};
        Vec3d Centre = Vec3d::Zero();
        float RiseOutOfFloor = 0.0f;
        // Whether `Centre` is not where `Relocation` takes the swept centre.
        bool Adjusted = false;
        bool HasRoom = false;
        // The share of the sweep gone when its centre is at the entry plane.
        float SweepFraction = 0.0f;
        bool StoppedAtSecondAperture = false;
    };

    // An aperture as one sweep sensed it.
    struct SensedAperture
    {
        ResolvedLinkEnd End{};
        ApertureSight Sight{};
    };

    SensedAperture SensedAt(const ResolvedLinkEnd& end, ApertureContact contact)
    {
        return SensedAperture{ .End = end, .Sight = { .Link = end.Id, .Side = end.Side, .Contact = contact } };
    }

    // A character's capsule as one sweep left it, standing along `Up`.
    struct CapsuleSweep
    {
        EntityId Entity;
        const CharacterController& Shape;
        Vec3d From;
        Vec3d Centre;
        Vec3d Up;
        Vec3d WishDir = Vec3d::Zero();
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
        const float reach = CapsuleHalfHeight(sweep.Shape);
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

    // A crossing under way is judged at its own aperture. Until the centre reaches that plane, another whose
    // plane it reaches comes first, and so does one the capsule touches in the tick it is clear of its own.
    SensedAperture ApertureJudged(const ResolvedLinks& links, const LinkCrossing& crossing, const CapsuleSweep& sweep)
    {
        if (crossing.Phase == CrossingPhase::Clear)
            return FirstApertureMet(links, crossing, sweep);
        const DockSide side = CrossingApertureSide(crossing);
        const std::optional<ResolvedLinkEnd> end = links.FindEnd(crossing.Link, side);
        if (!end)
            return SensedAt({ .Id = crossing.Link, .Side = side }, ApertureContact::Gone);
        SensedAperture own = SensedAt(*end, ContactWith(*end->Frame, sweep, crossing.Phase));
        if (CentreReachedPlane(own.Sight.Contact))
            return own;
        SensedAperture other = FirstApertureMet(links, crossing, sweep);
        const bool touchesOtherOnceClear =
            own.Sight.Contact == ApertureContact::Apart && other.Sight.Contact == ApertureContact::Touching;
        return CentreReachedPlane(other.Sight.Contact) || touchesOtherOnceClear ? other : own;
    }

    // Where the capsule stands past the exit: at `landing` if it stands as it was carried. One stood up along another
    // up may reach into something there, so it goes to the nearest place beside the exit with room.
    Vec3d StandingRoomFrom(const CharacterMoverPool* movers, const CapsuleSweep& sweep, const ApertureFrame& exit,
                           const Vec3d& upIfCarriedWhole, const Vec3d& upPastTheLink, const Vec3d& landing,
                           const std::optional<StaticCollisionSource>& around)
    {
        if (SameUp(upIfCarriedWhole, upPastTheLink) || movers == nullptr || !around)
            return landing;
        return NearestRoomToStandUp(movers->Physics(), sweep.Entity, sweep.Shape, exit, upPastTheLink, landing, *around)
            .value_or(landing);
    }

    // Where the sweep's centre crossed the entry plane, or a centre that began in front and is already behind it.
    ApertureCrossing PassedThrough(const ApertureFrame& entry, const CapsuleSweep& sweep)
    {
        return CrossApertureFromFront(entry, sweep.From, sweep.Centre, CapsuleFitTolerance(sweep.Shape.Radius))
            .value_or(ApertureCrossing{ .Point = sweep.Centre
                                                 + entry.Normal * -ApertureSignedDistance(entry, sweep.Centre) });
    }

    // The up it has stays: the body turns about it by the change in the yaw of the look, and moves by where the capsule
    // stood up.
    RigidRelocation RelocationKeepingUp(const World& world, EntityId entity, const Vec3d& centre,
                                        const Transform3f& mapping, const Vec3d& entryNormal,
                                        const Vec3d& stoodUp = Vec3d::Zero())
    {
        const Vec3d up = UpOf(world, entity);
        const Quatf aimRotation = AimRotationThrough(mapping.Rotation, entryNormal, up);
        const Quatf lookTurn = TurnInFrame(GravityFrameOf(world, entity), aimRotation);
        Transform3f pose = PoseMappingAbout(mapping, centre, TurnedLook(LookOf(world, entity), lookTurn).YawChange, up);
        pose.Position += stoodUp;
        return { .Mapping = mapping, .PoseMapping = pose, .AimRotation = aimRotation };
    }

    RigidRelocation RelocationTakingGravityAlong(const World& world, const ResolvedLink& link,
                                                 const Transform3f& mapping)
    {
        const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
        const std::uint64_t tick = relocations != nullptr ? relocations->CurrentTick() : 0;
        return { .Mapping = mapping,
                 .GravityCarriedBy = GravityFrameCause{ .Name = "link", .Source = link.Link, .Tick = tick } };
    }

    // Which way the character stands past the link.
    Vec3d UpPast(const World& world, const ResolvedLink& link, const Transform3f& mapping, const CapsuleSweep& sweep)
    {
        return link.Gravity == LinkGravity::Carried
            ? UpOf(CarriedGravityFrame(GravityFrameOf(world, sweep.Entity), mapping.Rotation))
            : sweep.Up;
    }

    // Where a centre that passed `entered` comes out: the swept centre carried through the link, moved to
    // at least ExitSeparation in front of the exit and to where the capsule stands up, and stopped short of
    // a second aperture the rest of the sweep reaches; and the rise it is owed out of a floor.
    // None while the zone past the end is not resident.
    std::optional<LinkArrival> ArrivalThrough(const World& world, const CharacterMoverPool* movers,
                                              const ResolvedLinks& links, const ResolvedLinkEnd& entered,
                                              const CapsuleSweep& sweep)
    {
        if (entered.Link == nullptr)
            return std::nullopt;
        const ResolvedLink& link = *entered.Link;
        const ApertureFrame& entry = *entered.Frame;
        const ApertureFrame& exit = *EndOf(link, OtherSide(entered.Side)).Frame;
        const Transform3f& mapping = MappingFrom(link, entered.Side);
        const Vec3d upPastTheLink = UpPast(world, link, mapping, sweep);
        LinkArrival arrival{ .Zone = ExitZone(link, entered.Side) };
        const Vec3d carried = mapping.TransformPoint(sweep.Centre);
        const float ahead = ApertureSignedDistance(exit, carried);
        const Vec3d landing = carried + exit.Normal * std::max(0.0f, ApertureTolerance::ExitSeparation - ahead);
        const std::optional<StaticCollisionSource> around =
            StaticCollisionAt(movers, link.Id, OtherSide(entered.Side));
        arrival.Centre = StandingRoomFrom(movers, sweep, exit, mapping.Rotation.RotateVector(sweep.Up), upPastTheLink,
                                          landing, around);
        Vec3d stoodUp = arrival.Centre - landing;

        const ApertureCrossing crossed = PassedThrough(entry, sweep);
        if (const std::optional<LinkEndCrossing> second = NextApertureAfterExit(
                links, link.Id, entered.Side, mapping.TransformPoint(crossed.Point), arrival.Centre))
        {
            arrival.Centre = second->Crossing.Point + second->End.Frame->Normal * ApertureStandOff(*second->End.Frame);
            arrival.StoppedAtSecondAperture = true;
            stoodUp = Vec3d::Zero();
        }
        arrival.Relocation = link.Gravity == LinkGravity::Carried
            ? RelocationTakingGravityAlong(world, link, mapping)
            : RelocationKeepingUp(world, sweep.Entity, sweep.Centre, mapping, entry.Normal, stoodUp);
        arrival.RiseOutOfFloor = ApertureFacesUp(exit, sweep.Up) ? link.ExitRise : 0.0f;
        arrival.Adjusted = arrival.Centre != carried + stoodUp;
        arrival.HasRoom = movers == nullptr
            || (around && CharacterHasRoomAt(movers->Physics(), sweep.Entity, sweep.Shape, upPastTheLink,
                                              arrival.Centre, *around));
        // The centre as it was before standing up, which is drawn after the plane.
        arrival.SweepFraction =
            FractionAtLinkedPlanes(entry, exit, sweep.From, arrival.Centre - stoodUp, crossed.Fraction);
        return arrival;
    }

    SensedAperture SenseAperture(const ResolvedLinks& links, const LinkCrossing& crossing, const CapsuleSweep& sweep)
    {
        SensedAperture sensed = ApertureJudged(links, crossing, sweep);
        if (sensed.Sight.Contact >= ApertureContact::Touching)
            sensed.Sight.InFloor = ApertureFacesUp(*sensed.End.Frame, sweep.Up);
        return sensed;
    }

    // Whether the link would take a character that touches it.
    CrossingAdmission AdmitCharacter(const World& world, const CharacterMoverPool* movers, EntityId entity,
                                     const LinkCrossing& crossing, const SensedAperture& sensed)
    {
        const auto refused = [](CrossingRefusal why) { return CrossingAdmission{ .Refusal = why }; };
        if (sensed.Sight.Contact < ApertureContact::Touching || ClearingItsExit(crossing, sensed.Sight))
            return {};
        // A machine that is not the authority keeps the answer the authority sent it.
        const bool wasRefusedHere =
            crossing.Refusal != CrossingRefusal::None && CrossingIsAt(crossing, sensed.End.Id, sensed.End.Side);
        if (wasRefusedHere && !IsSimulationAuthority(world))
            return refused(crossing.Refusal);
        const CrossingAdmission admitted = AdmitCrossing(world, entity, CrossingEndOf(sensed.End));
        if (admitted.Refusal != CrossingRefusal::None)
            return admitted;
        if (!StaticCollisionAt(movers, sensed.End.Id, OtherSide(sensed.End.Side)))
            return refused(CrossingRefusal::NoLocalCollision);
        return admitted;
    }

    // What the link says of a character that touches it and, for a centre that passed and the link takes,
    // where it comes out. The capsule needs room there, or the crossing is refused.
    struct Passage
    {
        CrossingAdmission Admitted{};
        std::optional<LinkArrival> Arrival{};
        // Where it is stood instead, having steered out of a fall.
        std::optional<Vec3d> CatchPlace{};
    };

    StaticCollisionSource CollisionAroundRim(const CharacterMoverPool* movers, const ResolvedLinkEnd& end)
    {
        return StaticCollisionAt(movers, end.Id, end.Side).value_or(StaticCollisionSource{});
    }

    // The first fall into a floor is never caught, so jumping in at a slant keeps its speed. A foot that met the rim
    // is knocked back towards the middle within the tick, so where the tick began counts too.
    std::optional<Vec3d> SteeredRimPlace(const CharacterMoverPool* movers, const LinkCrossing& crossing,
                                        const SensedAperture& sensed, const CapsuleSweep& sweep)
    {
        if (movers == nullptr || !crossing.FellThrough || !sensed.Sight.InFloor)
            return std::nullopt;
        const ApertureFrame& frame = *sensed.End.Frame;
        const StaticCollisionSource around = CollisionAroundRim(movers, sensed.End);
        const auto placeFrom = [&](const Vec3d& centre) {
            return RoomOnRimSteeredFor(movers->Physics(), sweep.Entity, sweep.Shape, frame, sweep.Up, centre,
                                       sweep.WishDir, around);
        };
        if (const std::optional<Vec3d> place = placeFrom(sweep.From))
            return place;
        return placeFrom(sensed.Sight.Contact == ApertureContact::CentrePassed ? PassedThrough(frame, sweep).Point
                                                                              : sweep.Centre);
    }

    Passage PassageOf(const World& world, const CharacterMoverPool* movers, const ResolvedLinks& links,
                      EntityId entity, const LinkCrossing& crossing, const SensedAperture& sensed,
                      const CapsuleSweep& sweep)
    {
        Passage passage{ .Admitted = AdmitCharacter(world, movers, entity, crossing, sensed) };
        if (passage.Admitted.Refusal != CrossingRefusal::None || ClearingItsExit(crossing, sensed.Sight))
            return passage;
        if (sensed.Sight.Contact == ApertureContact::CentrePassed)
        {
            passage.Arrival = ArrivalThrough(world, movers, links, sensed.End, sweep);
            if (passage.Arrival && !passage.Arrival->HasRoom)
                return Passage{ .Admitted = { .Refusal = CrossingRefusal::ExitBlocked } };
        }
        passage.CatchPlace = SteeredRimPlace(movers, crossing, sensed, sweep);
        return passage;
    }

    // Lifts at the gravity scale the character's motion was last composed with.
    void RaiseCharacterToRise(World& world, EntityId entity, float rise)
    {
        KinematicState* motion = world.TryGet<KinematicState>(entity);
        const MotionRequest* request = std::as_const(world).TryGet<MotionRequest>(entity);
        if (motion == nullptr || request == nullptr)
            return;
        const Gravity gravity = GravityOf(world, entity);
        motion->Velocity =
            VelocityRisingAtLeast(motion->Velocity, gravity.Up, gravity.Strength * request->GravityScale, rise);
    }

    // False, with nothing changed, when the relocation refused. A zone change the admission
    // names is left for the system that owns the RuntimeWorld.
    bool GoThrough(World& world, CharacterMoverPool* movers, EntityId entity, const ResolvedLinkEnd& entered,
                   const LinkArrival& arrival, const CrossingAdmission& admitted, SweepSpan span, LinkCrossings& log)
    {
        RigidRelocation relocation = arrival.Relocation;
        relocation.TickFraction = span.Begin + arrival.SweepFraction * (span.End - span.Begin);
        if (RelocateThroughLink(world, entity, relocation, CrossingEndOf(entered), admitted).Outcome
            != RelocationOutcome::Relocated)
            return false;
        if (admitted.Transfer)
            log.Transfers.push_back(ZoneTransfer{ entity, *admitted.Transfer });
        if (arrival.StoppedAtSecondAperture)
            log.CountLive(&LinkTraversalStats::DeferredSecondCrossings);
        if (arrival.Adjusted)
            PlaceCharacterCentre(world, movers, entity, arrival.Centre, CharacterPlacement::Continuous);
        if (arrival.RiseOutOfFloor > 0.0f)
            RaiseCharacterToRise(world, entity, arrival.RiseOutOfFloor);
        return true;
    }

    void HoldInFront(World& world, CharacterMoverPool* movers, EntityId entity, const ApertureFrame& frame,
                     const Vec3d& centre)
    {
        PlaceCharacterCentre(world, movers, entity, MovedToApertureStandOff(frame, centre),
                             CharacterPlacement::Continuous);
        if (KinematicState* motion = world.TryGet<KinematicState>(entity))
        {
            const float into = motion->Velocity.Dot(frame.Normal);
            if (into < 0.0f)
                motion->Velocity = motion->Velocity - frame.Normal * into;
        }
    }

    void PlaceOnRim(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& place, LinkCrossings& log)
    {
        PlaceCharacterCentre(world, movers, entity, place, CharacterPlacement::Continuous);
        if (KinematicState* motion = world.TryGet<KinematicState>(entity))
            motion->Velocity = Vec3d::Zero();
        log.CountLive(&LinkTraversalStats::PutOnRim);
    }

    // False when no side of the aperture's rim has room.
    bool PutOnNearestRim(World& world, CharacterMoverPool* movers, EntityId entity, const CapsuleSweep& sweep,
                         const ResolvedLinkEnd& end, LinkCrossings& log)
    {
        if (movers == nullptr)
            return false;
        const std::optional<Vec3d> place =
            NearestRoomOnRim(movers->Physics(), entity, sweep.Shape, *end.Frame, sweep.Up, sweep.Centre,
                             CollisionAroundRim(movers, end));
        if (place)
            PlaceOnRim(world, movers, entity, *place, log);
        return place.has_value();
    }

    bool HasStableSupport(const World& world, EntityId entity)
    {
        const SupportState* support = world.TryGetIfRegistered<SupportState>(entity);
        return support != nullptr && support->Kind == SupportKind::Stable;
    }

    void StoreCrossing(World& world, EntityId entity, const LinkCrossing& next)
    {
        const LinkCrossing* stored = std::as_const(world).TryGet<LinkCrossing>(entity);
        if (stored != nullptr && *stored != next)
            *world.TryGet<LinkCrossing>(entity) = next;
    }

    // Whether it was stood on the rim.
    bool KeepOut(World& world, CharacterMoverPool* movers, EntityId entity, const CapsuleSweep& sweep,
                 const ResolvedLinkEnd& end, const std::optional<Vec3d>& catchPlace, CrossingAction action,
                 LinkCrossings& log)
    {
        switch (action)
        {
        case CrossingAction::None:
        case CrossingAction::GoThrough: return false;
        case CrossingAction::HoldInFront: HoldInFront(world, movers, entity, *end.Frame, sweep.Centre); return false;
        case CrossingAction::CatchOnRim: PlaceOnRim(world, movers, entity, *catchPlace, log); return true;
        case CrossingAction::PutOnRimElseLeave: return PutOnNearestRim(world, movers, entity, sweep, end, log);
        case CrossingAction::PutOnRimElseHoldInFront:
            if (PutOnNearestRim(world, movers, entity, sweep, end, log))
                return true;
            HoldInFront(world, movers, entity, *end.Frame, sweep.Centre);
            return false;
        }
        return false;
    }
}

bool ApertureClosedTo(const World& world, EntityId character, LocalCollisionKey aperture)
{
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    const std::optional<ResolvedLinkEnd> end =
        links != nullptr ? links->FindEnd(aperture.Link, aperture.Side) : std::nullopt;
    return end && CrossingRefusalEverywhere(world, character, CrossingEndOf(*end)) != CrossingRefusal::None;
}

std::optional<StaticCollisionSource> StaticCollisionAt(const CharacterMoverPool* movers, LinkId link, DockSide side)
{
    const LocalCollisionSets* sets = movers != nullptr ? movers->LocalCollision() : nullptr;
    if (sets == nullptr)
        return StaticCollisionSource{};
    return sets->Find(LocalCollisionKey{ link, side });
}

void AdvanceLinkCrossing(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& from,
                         const Vec3d& to, SweepSpan span, const Vec3d& wishDir)
{
    const World& reader = world;
    const ResolvedLinks* links = reader.TryGetResource<ResolvedLinks>();
    const LinkCrossing* held = reader.TryGetIfRegistered<LinkCrossing>(entity);
    const CharacterController* shape = reader.TryGetIfRegistered<CharacterController>(entity);
    if (links == nullptr || held == nullptr || shape == nullptr)
        return;

    LinkCrossing crossing = *held;
    if (HasStableSupport(reader, entity))
        crossing.FellThrough = false;
    const CapsuleSweep sweep{ .Entity = entity,
                              .Shape = *shape,
                              .From = from,
                              .Centre = to,
                              .Up = UpOf(world, entity),
                              .WishDir = wishDir };
    const SensedAperture sensed = SenseAperture(*links, crossing, sweep);
    if (crossing.Phase == CrossingPhase::Clear && sensed.Sight.Contact == ApertureContact::Apart)
    {
        StoreCrossing(world, entity, crossing);
        return;
    }

    LinkCrossings& log = EnsureLinkCrossings(world);
    const Passage passage = PassageOf(reader, movers, *links, entity, crossing, sensed, sweep);
    ApertureSight seen = sensed.Sight;
    seen.CanCatchOnRim = passage.CatchPlace.has_value();
    if (passage.Arrival)
        seen.Arrival = ArrivalPlace{ .Zone = passage.Arrival->Zone, .Centre = passage.Arrival->Centre };
    CrossingDecision decision = DecideLinkCrossing(crossing, seen, passage.Admitted.Refusal);
    if (decision.Action == CrossingAction::GoThrough
        && !GoThrough(world, movers, entity, sensed.End, *passage.Arrival, passage.Admitted, span, log))
        decision = DecideLinkCrossing(crossing, seen, CrossingRefusal::RelocationRefused);

    // Stood on a rim it has no support for a tick or more, and would be caught again until then.
    if (KeepOut(world, movers, entity, sweep, sensed.End, passage.CatchPlace, decision.Action, log))
        decision.Next.FellThrough = false;

    StoreCrossing(world, entity, decision.Next);

    for (LinkCrossingEvent event : decision.Events())
    {
        event.Entity = entity;
        RecordLinkCrossing(log, event);
    }
}

bool CarryCharacterThroughLink(World& world, EntityId character, const ResolvedLinkEnd& entered, LinkWay way,
                               float tickFraction)
{
    const World& reader = world;
    const LocalTransform* placed = reader.TryGet<LocalTransform>(character);
    if (entered.Link == nullptr || placed == nullptr)
        return false;
    CrossingEnd end = CrossingEndOf(entered);
    if (way == LinkWay::Back)
        end.Directions = DockDirectionBoth;
    const CrossingAdmission admitted = AdmitCrossing(reader, character, end);
    if (admitted.Refusal != CrossingRefusal::None)
        return false;

    // Whoever is carried by what they ride keeps their up, whatever the link's Gravity says: the ride falls to the
    // World's floor past any link.
    const Transform3f& mapping = MappingFrom(*entered.Link, entered.Side);
    const LinkArrival arrival{
        .Relocation = RelocationKeepingUp(reader, character, placed->Value.Position, mapping, entered.Frame->Normal),
        .Zone = ExitZone(*entered.Link, entered.Side),
        .Centre = mapping.TransformPoint(placed->Value.Position),
        .SweepFraction = tickFraction,
    };
    LinkCrossings& log = EnsureLinkCrossings(world);
    if (!GoThrough(world, nullptr, character, entered, arrival, admitted, {}, log))
        return false;
    RecordLinkCrossing(log, LinkCrossingEvent{ .Kind = LinkCrossingEventKind::Committed,
                                               .Entity = character,
                                               .Link = entered.Id,
                                               .Entered = entered.Side,
                                               .Destination = arrival.Zone,
                                               .Centre = arrival.Centre });
    return true;
}
