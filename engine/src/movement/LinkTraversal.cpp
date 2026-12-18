#include <movement/LinkTraversal.h>

#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/components/CharacterFacts.h>
#include <physics/CharacterMoverPool.h>
#include <physics/LocalCollisionSets.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/CharacterController.h>
#include <world/SimulationAuthority.h>
#include <world/WorldGravity.h>
#include <world/relocation/Relocation.h>
#include <zone/CrossingAdmission.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>
#include <optional>
#include <span>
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

    using LinkEnd = ResolvedLinkEnd;

    std::optional<LinkEnd> FindEnd(const ResolvedLinks& links, LinkId id, DockSide side)
    {
        if (const ResolvedLink* link = links.Find(id))
            return EndOf(*link, side);
        if (const WaitingLinkEnd* waiting = links.FindWaiting(id); waiting != nullptr && waiting->Side == side)
            return EndOf(*waiting);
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

    // A centre already behind the plane counts as passing it when it is inside the
    // rectangle the capsule fits and the crossing began in front. With none under
    // way, a sweep that began behind the plane meets the back of the aperture: nothing.
    Observation Observe(const ApertureFrame& frame, const Vec3d& from, const Capsule& capsule, float margin,
                        bool beganInFront)
    {
        if (std::optional<ApertureCrossing> passed = CentrePasses(frame, from, capsule.Centre, capsule.Radius))
            return Observation{ CrossingInput::CentrePassed, passed };
        if (!Touches(frame, capsule, margin))
            return Observation{};
        const float behind = -ApertureSignedDistance(frame, capsule.Centre);
        if (!beganInFront && behind > 0.0f && ApertureSignedDistance(frame, from) < -ApertureTolerance::PlaneSide)
            return Observation{};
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

    bool SameEnd(const LinkEnd& a, LinkId id, DockSide side) { return a.Id == id && a.Side == side; }

    // A passed centre first, earliest first; then a centre behind the plane; then
    // the lowest link id the capsule touches.
    Candidate ChooseCandidate(const ResolvedLinks& links, const Vec3d& from, const Capsule& capsule,
                              const LinkEnd* excluded = nullptr)
    {
        const auto accepted = [&](const LinkEnd& end) {
            return end.Participation.Physics && (excluded == nullptr || !SameEnd(end, excluded->Id, excluded->Side));
        };
        if (const std::optional<LinkEndCrossing> passed = FirstApertureCrossing(
                links.Active(), links.Waiting(), from, capsule.Centre, FitTolerance(capsule.Radius), accepted))
            return Candidate{ .End = passed->End, .Seen = Observation{ CrossingInput::CentrePassed, passed->Crossing } };

        Candidate best;
        const float reach = capsule.Radius + capsule.HalfSegment;
        ForEachLinkEnd(links.Active(), links.Waiting(), [&](const LinkEnd& end) {
            if (!accepted(end))
                return;
            // A sweep that stays wholly on one side, beyond the capsule's reach, touches and passes nothing.
            const float start = ApertureSignedDistance(*end.Frame, from);
            const float finish = ApertureSignedDistance(*end.Frame, capsule.Centre);
            if (std::min(start, finish) > reach || std::max(start, finish) < -reach)
                return;
            // Ends arrive in link id order, side A first, so only a strictly better kind replaces the one held.
            const Observation seen = Observe(*end.Frame, from, capsule, 0.0f, false);
            if (Rank(seen.Input) > Rank(best.Seen.Input))
                best = Candidate{ .End = end, .Seen = seen };
        });
        return best;
    }

    void SetCrossing(World& world, EntityId entity, const LinkCrossing& value)
    {
        if (LinkCrossing* state = world.TryGet<LinkCrossing>(entity))
            *state = value;
    }

    void Record(LinkCrossings& log, LinkCrossingEvent event)
    {
        event.Origin = log.Recording;
        log.Events.push_back(event);
        LinkTraversalStats& stats = log.Stats;
        if (event.Origin == LinkCrossingOrigin::Replayed)
        {
            ++stats.ReplayedEvents;
            return;
        }
        switch (event.Kind)
        {
        case LinkCrossingEventKind::OverlapBegan: ++stats.OverlapStarts; break;
        case LinkCrossingEventKind::Committed: ++stats.Commits; break;
        case LinkCrossingEventKind::BackedOut: ++stats.BackOuts; break;
        case LinkCrossingEventKind::Cleared: ++stats.Cleared; break;
        case LinkCrossingEventKind::Abandoned: ++stats.Abandoned; break;
        case LinkCrossingEventKind::Held: ++stats.Refusals[static_cast<std::size_t>(event.Refusal)]; break;
        case LinkCrossingEventKind::CentreBehind: ++stats.CentresBehind; break;
        case LinkCrossingEventKind::Reconciled: break;
        }
    }

    Vec3d ExitCentre(const ResolvedLink& link, DockSide entered, const Vec3d& centre)
    {
        const Vec3d carried = MappingFrom(link, entered).TransformPoint(centre);
        const ApertureFrame& exit = *EndOf(link, OtherSide(entered)).Frame;
        const float ahead = ApertureSignedDistance(exit, carried);
        return ahead < ApertureTolerance::ExitSeparation
            ? carried + exit.Normal * (ApertureTolerance::ExitSeparation - ahead)
            : carried;
    }

    struct ExitPlacement
    {
        Vec3d Centre;
        bool StoppedAtSecondAperture = false;
    };

    // Where a committing character comes out: ExitCentre, unless the tick's remainder
    // reaches a second aperture, which it stops in front of (one hop a tick).
    ExitPlacement PlaceAtExit(const ResolvedLinks& links, const LinkEnd& entered, const ApertureCrossing& crossing,
                              const Vec3d& centre)
    {
        const ResolvedLink& link = *entered.Link;
        ExitPlacement placement{ .Centre = ExitCentre(link, entered.Side, centre) };
        const Vec3d crossedAt = MappingFrom(link, entered.Side).TransformPoint(crossing.Point);
        if (const std::optional<LinkEndCrossing> second =
                NextApertureAfterExit(links, link.Id, entered.Side, crossedAt, placement.Centre))
        {
            placement.Centre = second->Crossing.Point + second->End.Frame->Normal * ApertureTolerance::PlaneSide;
            placement.StoppedAtSecondAperture = true;
        }
        return placement;
    }

    // Where along the sweep the drawn pose, blended from `from` to `placed` carried
    // back, crosses the entry plane: what the presentation must agree with.
    float FractionReachingExit(const ApertureFrame& entry, const ApertureFrame& exit, const Vec3d& from,
                               const Vec3d& placed, float swept)
    {
        const float before = ApertureSignedDistance(entry, from);
        const float after = ApertureSignedDistance(exit, placed);
        return before + after > 0.0f ? std::clamp(before / (before + after), 0.0f, 1.0f) : swept;
    }

    // Relocates the character through the link and places it on the far side;
    // false when the relocation refused, having changed nothing. A zone change
    // the admission names is left for the system that owns the RuntimeWorld.
    bool Commit(World& world, CharacterMoverPool* movers, EntityId entity, const LinkEnd& entered,
                const CrossingAdmission& admitted, const ApertureCrossing& crossing, const Vec3d& from,
                const Capsule& capsule, SweepSpan span, LinkCrossings& log, const ResolvedLinks& links,
                Vec3d& placed)
    {
        const ResolvedLink& link = *entered.Link;
        const Transform3f& mapping = MappingFrom(link, entered.Side);
        const ExitPlacement exitPlacement = PlaceAtExit(links, entered, crossing, capsule.Centre);
        const Vec3d centre = exitPlacement.Centre;

        const ApertureFrame& exit = *EndOf(link, OtherSide(entered.Side)).Frame;
        const float fraction = FractionReachingExit(*entered.Frame, exit, from, centre, crossing.Fraction);
        const RigidRelocation relocation{
            .Mapping = mapping,
            .TickFraction = span.Begin + fraction * (span.End - span.Begin),
        };
        if (RelocateThroughLink(world, entity, relocation, CrossingEndOf(entered), admitted).Outcome
            != RelocationOutcome::Relocated)
            return false;
        if (admitted.Transfer.has_value())
            log.Transfers.push_back(ZoneTransfer{ entity, *admitted.Transfer });
        if (exitPlacement.StoppedAtSecondAperture && log.Recording == LinkCrossingOrigin::Live)
            ++log.Stats.DeferredSecondCrossings;

        if (centre != mapping.TransformPoint(capsule.Centre))
            PlaceCharacterCentre(world, movers, entity, centre, CharacterPlacement::Continuous);
        placed = centre;
        return true;
    }

    // Whether a centre at the plane may pass it, given the crossing under way before the sweep.
    CrossingAdmission JudgeAtPlane(const World& world, CharacterMoverPool* movers, EntityId entity,
                                   const CharacterController& shape, const ResolvedLinks& links,
                                   const Candidate& judged, const Vec3d& centre, const LinkCrossing& before)
    {
        const auto refused = [](CrossingRefusal why) { return CrossingAdmission{ .Refusal = why }; };
        if (before.Phase == CrossingPhase::Committed)
            return refused(CrossingRefusal::ReverseBeforeClear);
        const bool sameAperture =
            before.Phase == CrossingPhase::Overlapping && SameEnd(judged.End, before.Link, before.Entered);
        if (sameAperture && before.Refusal != CrossingRefusal::None && !IsSimulationAuthority(world))
            return refused(before.Refusal);
        const CrossingAdmission admitted = AdmitCrossing(world, entity, CrossingEndOf(judged.End));
        if (admitted.Refusal != CrossingRefusal::None)
            return admitted;
        const std::optional<StaticCollisionSource> exitCollision =
            StaticCollisionAt(movers, judged.End.Id, OtherSide(judged.End.Side));
        if (!exitCollision)
            return refused(CrossingRefusal::NoLocalCollision);
        if (judged.Seen.Input == CrossingInput::CentrePassed && movers != nullptr
            && !CharacterHasRoomAt(movers->Physics(), entity, shape,
                                   PlaceAtExit(links, judged.End, *judged.Seen.Crossing, centre).Centre,
                                   *exitCollision))
            return refused(CrossingRefusal::ExitBlocked);
        return admitted;
    }

    // Out of an opening in a floor that will not carry the character, which has nothing under it there.
    bool PutOnRim(World& world, CharacterMoverPool* movers, EntityId entity, const CharacterController& shape,
                  const LinkEnd& end, const Vec3d& up, const Vec3d& centre)
    {
        if (movers == nullptr)
            return false;
        const std::optional<Vec3d> rim =
            NearestRoomOnRim(movers->Physics(), entity, shape, *end.Frame, up, centre,
                             StaticCollisionAt(movers, end.Id, end.Side).value_or(StaticCollisionSource{}));
        if (!rim)
            return false;
        PlaceCharacterCentre(world, movers, entity, *rim, CharacterPlacement::Continuous);
        if (KinematicState* motion = world.TryGet<KinematicState>(entity))
            motion->Velocity = Vec3d::Zero();
        return true;
    }

    // Keeps a centre a sweep took to or behind the plane out of the opening: on the rim of one
    // in a floor, else held in front of the plane when `held`.
    void KeepOut(World& world, CharacterMoverPool* movers, EntityId entity, const CharacterController& shape,
                 const LinkEnd& end, const Vec3d& centre, bool held, LinkCrossings& log)
    {
        const Vec3d up = GravityOf(world).Up;
        if (ApertureFacesUp(*end.Frame, up) && PutOnRim(world, movers, entity, shape, end, up, centre))
            log.Stats.PutOnRim += log.Recording == LinkCrossingOrigin::Live ? 1u : 0u;
        else if (held)
            Hold(world, movers, entity, *end.Frame, centre);
    }

    CollisionShape ShrunkCapsule(const CharacterController& shape)
    {
        return CollisionShape::MakeCapsule(std::max(0.0f, shape.Radius - ApertureTolerance::CapsuleRoom),
                                           CapsuleHalfSegment(shape));
    }

    PhysicsQueryFilter SolidAround(const EntityId& entity, StaticCollisionSource staticCollision)
    {
        return PhysicsQueryFilter{ .IgnoreEntities = std::span(&entity, 1),
                                   .IncludeCharacters = false,
                                   .StaticCollision = staticCollision };
    }

    // Whether the capsule CharacterHasRoomAt tests meets nothing on the straight way from `from` to `to`.
    bool CharacterReaches(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                          const Vec3d& from, const Vec3d& to, StaticCollisionSource staticCollision)
    {
        const Vec3d path = to - from;
        const float length = path.Magnitude();
        return !PhysicsQueries(physics)
                    .SweepShape(ShrunkCapsule(shape), from, Quatf::Identity(), path * (1.0f / length), length,
                                SolidAround(entity, staticCollision))
                    .Hit;
    }

    Vec3d OnPlane(const ApertureFrame& frame, const Vec2d& at)
    {
        return frame.Origin + frame.Right * at.X + frame.Up * at.Y;
    }

    // The nearest point in the plane to `at` where the capsule's centre may pass.
    Vec2d WithinFit(const ApertureFrame& frame, const Vec2d& at, float radius)
    {
        const float fitX = std::max(0.0f, frame.HalfExtents.X + FitTolerance(radius));
        const float fitY = std::max(0.0f, frame.HalfExtents.Y + FitTolerance(radius));
        return Vec2d{ std::clamp(at.X, -fitX, fitX), std::clamp(at.Y, -fitY, fitY) };
    }

    // How far the capsule's centre stands off a plane it touches, its axis along `up`.
    float CapsuleStandOff(const CharacterController& shape, const Vec3d& normal, const Vec3d& up)
    {
        return shape.Radius + CapsuleHalfSegment(shape) * std::abs(normal.Dot(up));
    }

    void NearestFirst(std::span<Vec3d> candidates, const Vec3d& centre)
    {
        std::ranges::stable_sort(candidates, {},
                                 [&](const Vec3d& candidate) { return (candidate - centre).SqrMagnitude(); });
    }
}

bool CharacterHasRoomAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                        const Vec3d& centre, StaticCollisionSource staticCollision)
{
    std::vector<EntityId> blocking;
    PhysicsQueries(physics).OverlapShape(ShrunkCapsule(shape), centre, Quatf::Identity(), blocking,
                                         SolidAround(entity, staticCollision));
    return blocking.empty();
}

std::optional<Vec3d> NearestRoomInFront(const PhysicsWorld* physics, EntityId entity,
                                        const CharacterController& shape, const ApertureFrame& frame,
                                        const Vec3d& centre, StaticCollisionSource around)
{
    const Vec2d lateral = ApertureCoordinates(frame, centre);
    const float clear = CapsuleStandOff(shape, frame.Normal, Vec3d::Up());
    std::array<Vec3d, 8> candidates{};
    std::size_t count = 0;
    for (const Vec2d& at : { lateral, WithinFit(frame, lateral, shape.Radius) })
        for (const float out : { ApertureTolerance::ExitSeparation, clear * 0.5f, clear,
                                 clear + ApertureTolerance::ClearHysteresis })
            candidates[count++] = OnPlane(frame, at) + frame.Normal * out;
    NearestFirst(candidates, centre);
    const auto roomy = std::ranges::find_if(candidates, [&](const Vec3d& candidate) {
        return physics == nullptr || CharacterHasRoomAt(*physics, entity, shape, candidate, around);
    });
    return roomy != candidates.end() ? std::optional(*roomy) : std::nullopt;
}

std::optional<Vec3d> NearestRoomOnRim(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                                      const ApertureFrame& frame, const Vec3d& up, const Vec3d& centre,
                                      StaticCollisionSource around)
{
    const Vec2d lateral = ApertureCoordinates(frame, centre);
    const Vec3d lift = frame.Normal * (CapsuleStandOff(shape, frame.Normal, up) + std::max(0.0f, shape.SkinWidth));
    const Vec3d over = OnPlane(frame, WithinFit(frame, lateral, shape.Radius)) + lift;
    const auto stands = [&](const Vec3d& pose) {
        return CharacterReaches(physics, entity, shape, over, pose, around)
            && !CharacterHasRoomAt(physics, entity, shape,
                                   pose - up * (shape.SkinWidth + 2.0f * ApertureTolerance::CapsuleRoom), around);
    };
    const Vec2d half = frame.HalfExtents;
    const float alongX = std::clamp(lateral.X, -half.X, half.X);
    const float alongY = std::clamp(lateral.Y, -half.Y, half.Y);
    for (const float out : { shape.Radius + ApertureTolerance::ClearHysteresis + ApertureTolerance::CapsuleFit,
                             ApertureTolerance::ExitSeparation })
    {
        std::array<Vec3d, 4> sides{ OnPlane(frame, { half.X + out, alongY }) + lift,
                                    OnPlane(frame, { -half.X - out, alongY }) + lift,
                                    OnPlane(frame, { alongX, half.Y + out }) + lift,
                                    OnPlane(frame, { alongX, -half.Y - out }) + lift };
        NearestFirst(sides, centre);
        if (const auto found = std::ranges::find_if(sides, stands); found != sides.end())
            return *found;
    }
    return std::nullopt;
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

LinkCrossingReplay::LinkCrossingReplay(World& world)
    : Log(&EnsureLinkCrossings(world))
    , Outer(Log->Recording)
{
    Log->Recording = LinkCrossingOrigin::Replayed;
}

LinkCrossingReplay::~LinkCrossingReplay()
{
    Log->Recording = Outer;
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
                           .HalfSegment = CapsuleHalfSegment(*shape) };
    LinkCrossings& log = EnsureLinkCrossings(world);
    LinkCrossing before = *held;
    const auto record = [&](LinkCrossingEventKind kind, LinkId link, DockSide entered, CrossingRefusal refusal) {
        Record(log, LinkCrossingEvent{ .Kind = kind, .Entity = entity, .Link = link, .Entered = entered,
                                       .Refusal = refusal });
    };
    const auto end = [&](LinkCrossingEventKind kind) {
        LinkCrossing ended = before;
        EndLinkCrossing(ended);
        SetCrossing(world, entity, ended);
        record(kind, before.Link, before.Entered, CrossingRefusal::None);
        before = ended;
    };

    Candidate judged;
    if (before.Phase != CrossingPhase::Clear)
    {
        const std::optional<LinkEnd> found = FindEnd(*links, before.Link, CrossingApertureSide(before));
        if (!found)
        {
            end(LinkCrossingEventKind::Abandoned);
            return;
        }
        judged.End = *found;
        judged.Seen = Observe(*found->Frame, from, capsule, ApertureTolerance::ClearHysteresis,
                              before.Phase == CrossingPhase::Overlapping);
        // Straight back through the exit, inside the rectangle the capsule fits, is a
        // crossing the other way; leaving it through another aperture is one there.
        if (before.Phase == CrossingPhase::Committed && judged.Seen.Input == CrossingInput::CentrePassed)
            end(LinkCrossingEventKind::Cleared);
        else if (before.Phase == CrossingPhase::Committed && judged.Seen.Input != CrossingInput::CentreBehind)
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
    const bool sameAperture = before.Phase == CrossingPhase::Overlapping && before.Link == judged.End.Id
        && before.Entered == judged.End.Side;
    const CrossingAdmission admitted =
        atPlane ? JudgeAtPlane(world, movers, entity, *shape, *links, judged, capsule.Centre, before)
                : CrossingAdmission{};
    CrossingRefusal refusal = admitted.Refusal;
    if (judged.Seen.Input == CrossingInput::CentreBehind && entering)
        record(LinkCrossingEventKind::CentreBehind, judged.End.Id, judged.End.Side, refusal);
    CrossingStep step = StepCrossingPhase(before.Phase, judged.Seen.Input, refusal == CrossingRefusal::None);

    Vec3d centre = to;
    if (step.Action == CrossingAction::Commit)
    {
        const bool relocated =
            Commit(world, movers, entity, judged.End, admitted, *judged.Seen.Crossing, from, capsule, span, log, *links,
                   centre);
        if (!relocated)
            refusal = CrossingRefusal::RelocationRefused;
        step = StepCrossingPhase(before.Phase,
                                 relocated ? CrossingInput::Relocated : CrossingInput::RelocationRefused, false);
    }

    const DockSide entered = entering ? judged.End.Side : before.Entered;
    LinkCrossing next = step.Next == CrossingPhase::Clear
        ? LinkCrossing{}
        : LinkCrossing{ .Link = judged.End.Id, .Entered = entered, .Phase = step.Next };
    if (next.Phase == CrossingPhase::Overlapping)
        next.Refusal = atPlane ? refusal : (sameAperture ? before.Refusal : CrossingRefusal::None);
    // The relocation ended the crossing it found, so a commit always writes.
    if (step.Next == CrossingPhase::Committed || before.Phase != next.Phase || before.Link != next.Link
        || before.Entered != next.Entered || before.Refusal != next.Refusal)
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
    const bool holds = step.Action == CrossingAction::Hold;
    if (holds || judged.Seen.Input == CrossingInput::CentreBehind)
        KeepOut(world, movers, entity, *shape, judged.End, to, holds, log);
    if (holds)
        record(LinkCrossingEventKind::Held, judged.End.Id, entered, refusal);
    if (before.Phase == CrossingPhase::Clear && step.Next == CrossingPhase::Overlapping)
        record(LinkCrossingEventKind::OverlapBegan, judged.End.Id, entered, refusal);
    else if (before.Phase != CrossingPhase::Clear && step.Next == CrossingPhase::Clear)
        record(before.Phase == CrossingPhase::Committed ? LinkCrossingEventKind::Cleared
                                                        : LinkCrossingEventKind::BackedOut,
               before.Link, before.Entered, CrossingRefusal::None);
}
