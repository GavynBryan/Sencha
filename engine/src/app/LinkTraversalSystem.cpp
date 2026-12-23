#include <app/LinkTraversalSystem.h>

#include <app/GameContexts.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/Logger.h>
#include <debug/DebugLines.h>
#include <ecs/EntityText.h>
#include <ecs/World.h>
#include <logic/ResponsesSystem.h>
#include <movement/CharacterRoom.h>
#include <movement/LinkCrossedEvent.h>
#include <movement/LinkTraversal.h>
#include <movement/MovementIntent.h>
#include <movement/components/LinkCrossing.h>
#include <app/SessionParticipantProjection.h>
#include <carry/BodyCarrySystem.h>
#include <participant/LocalControl.h>
#include <physics/BodiesAtApertures.h>
#include <physics/CollisionShape.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsQueries.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <seat/SeatSystem.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <format>
#include <span>
#include <string>

namespace
{
    constexpr std::string_view kDebugDrawCVar = "world.links.traversal.debug.draw";
    constexpr std::string_view kDebugChannel = "world.links.traversal";
    const Vec4 kOverlappingColor{ 0.3f, 0.95f, 0.4f, 1.0f };
    const Vec4 kCommittedColor{ 0.95f, 0.9f, 0.3f, 1.0f };
    const Vec4 kRefusedColor{ 0.95f, 0.25f, 0.2f, 1.0f };
    constexpr float kMarkerSize = 0.1f;

    const char* PhaseName(CrossingPhase phase)
    {
        switch (phase)
        {
        case CrossingPhase::Clear: return "clear";
        case CrossingPhase::Overlapping: return "overlapping";
        case CrossingPhase::Committed: return "committed";
        }
        return "unknown";
    }


    const char* SideName(DockSide side) { return side == DockSide::A ? "A" : "B"; }

    Vec3d CentreOf(const World& world, EntityId entity)
    {
        const LocalTransform* local = world.TryGet<LocalTransform>(entity);
        return local != nullptr ? local->Value.Position : Vec3d::Zero();
    }

    void DescribeLocalCollision(ConsoleResult& result, const LocalCollisionSets* sets)
    {
        if (sets == nullptr)
            return;
        const LocalCollisionStats& stats = sets->Stats();
        result.Info(std::format("local collision: {} sets alive (largest {} triangles), {} links built over {} builds, "
                                "{} removed; refused: {} over the triangle cap, {} build failures; {} apertures with "
                                "a surface across them, {} choices beyond reach",
                                stats.Alive, stats.LargestTriangles, stats.LinksBuilt, stats.Builds,
                                stats.LinksRemoved, stats.OverTriangleCap, stats.BuildFailures,
                                stats.EmbeddedApertures, stats.BeyondReach));
    }

    void DescribeRefusals(ConsoleResult& result, std::string_view what, std::span<const std::uint64_t> refusals)
    {
        for (std::size_t reason = 1; reason < refusals.size(); ++reason)
            if (refusals[reason] > 0)
                result.Info(std::format("{}, {}: {}", what, CrossingRefusalName(static_cast<CrossingRefusal>(reason)),
                                        refusals[reason]));
    }

    std::optional<ApertureExit> ExitOf(const ResolvedLinkEnd& entered)
    {
        if (entered.Link == nullptr)
            return std::nullopt;
        return ApertureExit{ *EndOf(*entered.Link, OtherSide(entered.Side)).Frame,
                             MappingFrom(*entered.Link, entered.Side) };
    }

    void DescribeBodies(ConsoleResult& result, const BodiesAtApertures* bodies, const PhysicsWorld* physics,
                        const BodyCrossingStats& stats)
    {
        if (bodies == nullptr)
            return;
        if (physics != nullptr)
            result.Info(std::format("{} contacts through a link, {} bodies reach through one",
                                    physics->LinkContactCount(), physics->LinkImageCount()));
        const auto standing =
            std::ranges::count_if(bodies->Sweeps(), [](const BodySweep& sweep) { return sweep.At.has_value(); });
        result.Info(std::format("bodies: {} in an opening, {} crossed, {} stopped at a second aperture, {} put in front "
                                "of an opening they could not stay in",
                                standing, stats.Crossed, stats.StoppedAtSecondAperture, bodies->PutInFront()));
        DescribeRefusals(result, "bodies held", stats.Held);
    }

    ConsoleResult DescribeTraversal(const World& world, const std::vector<LinkTraversalSystem::Straddler>& straddlers,
                                    const LocalCollisionSets* sets)
    {
        ConsoleResult result;
        DescribeLocalCollision(result, sets);
        const LinkCrossings* crossings = world.TryGetResource<LinkCrossings>();
        const LinkTraversalStats stats = crossings != nullptr ? crossings->Stats : LinkTraversalStats{};
        result.Info(std::format("{} overlaps, {} commits, {} back-outs, {} cleared, {} abandoned, {} deferred second "
                                "crossings, {} forced-teardown resolutions",
                                stats.OverlapStarts, stats.Commits, stats.BackOuts, stats.Cleared, stats.Abandoned,
                                stats.DeferredSecondCrossings, stats.ForcedTeardownResolutions));
        result.Info(std::format("leases: {} acquired, {} released, {} lost; {} rescued from behind a plane, {} put "
                                "back on the rim of an opening in a floor; {} events re-derived by prediction "
                                "replays, {} reconciled focuses left on an ambiguous position",
                                stats.LeaseAcquisitions, stats.LeaseReleases, stats.LeasesLost, stats.Rescues,
                                stats.PutOnRim, stats.ReplayedEvents, stats.AmbiguousFocusAfterReplay));
        DescribeRefusals(result, "refused", stats.Refusals);
        for (const LinkTraversalSystem::Straddler& straddler : straddlers)
        {
            const LinkCrossing* crossing = world.TryGet<LinkCrossing>(straddler.Entity);
            std::string line = "  ";
            AppendEntityText(line, straddler.Entity);
            line += std::format(" {} link {} side {}", PhaseName(crossing != nullptr ? crossing->Phase
                                                                                      : CrossingPhase::Clear),
                                LinkIdToString(straddler.Link), SideName(straddler.On));
            if (straddler.LastRefusal != CrossingRefusal::None)
                line += std::format(", held: {}", CrossingRefusalName(straddler.LastRefusal));
            result.Info(std::move(line));
        }
        return result;
    }
}

LinkTraversalSystem::LinkTraversalSystem(RuntimeWorld& runtime, Services services)
    : Runtime(runtime)
    , Entities(runtime.Entities())
    , Host(std::move(services))
{
    (void)EnsureLinkCrossings(Entities);
    if (Host.Movers != nullptr)
        Host.Movers->SetApertureClosedTo(&ApertureClosedTo);
    if (Host.AtApertures != nullptr)
        Host.AtApertures->SetClosedTo(&ApertureClosedToBody);
    if (Host.Console == nullptr)
        return;
    Host.Console->RegisterCVar({
        .Name = std::string(kDebugDrawCVar),
        .Owner = "world",
        .Type = CVarType::Bool,
        .DefaultValue = false,
        .CurrentValue = false,
        .Help = "Draws each character crossing a link: its capsule's reach behind the plane, coloured by phase, and "
                "the aperture in red while it holds the character back (world.links.traversal names why).",
        .Source = { "world" },
    });
    (void)Host.Console->RegisterCommand({
        .Name = "world.links.traversal",
        .Owner = "world",
        .Usage = "world.links.traversal",
        .Help = "Prints the local collision and link traversal counters and every character crossing a link.",
        .Callback = [this](ConsoleExecutionContext&, std::span<const std::string>) {
            ConsoleResult result = DescribeTraversal(
                Entities, Straddlers_, Host.Movers != nullptr ? Host.Movers->LocalCollision() : nullptr);
            DescribeBodies(result, Host.AtApertures, Host.Physics, BodyStats_);
            return result;
        },
    });
}

void LinkTraversalSystem::PreSimulate(PreSimulateContext&)
{
    const ResolvedLinks* links = Entities.TryGetResource<ResolvedLinks>();
    const bool linked = links != nullptr && (!links->Active().empty() || !links->Waiting().empty());
    if (!linked && Idle())
        return;
    ReconcileLocalCollision();
    PollLeases();
    if (Host.Movers != nullptr)
        Host.Movers->RecordSweeps(linked || !Straddlers_.empty());
    WatchBodies();
    Draw();
}

void LinkTraversalSystem::WatchBodies()
{
    if (Host.AtApertures == nullptr)
        return;
    std::vector<KeyedAperture> apertures;
    if (const ResolvedLinks* links = Entities.TryGetResource<ResolvedLinks>())
        ForEachLinkEnd(links->Active(), links->Waiting(), [&](const ResolvedLinkEnd& end) {
            if (end.Participation.Physics)
                apertures.push_back({ { end.Id, end.Side }, *end.Frame, ExitOf(end) });
        });
    Host.AtApertures->Watch(std::move(apertures));
}

bool LinkTraversalSystem::Idle() const
{
    if (!Straddlers_.empty() || Drawing || (Host.AtApertures != nullptr && Host.AtApertures->WatchesAny()))
        return false;
    if (Host.Movers == nullptr)
        return true;
    const LocalCollisionSets* sets = Host.Movers->LocalCollision();
    return !Host.Movers->RecordsSweeps() && (sets == nullptr || !sets->HoldsAny());
}

void LinkTraversalSystem::ReconcileLocalCollision()
{
    LocalCollisionSets* sets = Host.Movers != nullptr ? Host.Movers->LocalCollision() : nullptr;
    if (sets == nullptr)
        return;
    const std::span<const ResolvedLink> active = ActiveLinksOf(Entities);
    sets->Reconcile(active);
    if (Host.Bodies == nullptr)
        return;
    for (const ResolvedLink& link : active)
        if (Host.Bodies->HoldsBodiesOf(link.PartitionA) && Host.Bodies->HoldsBodiesOf(link.PartitionB))
            sets->BuildIfPending(link.Id);
}

void LinkTraversalSystem::FixedLogic(FixedLogicContext&)
{
    ResolveVanishedLinks();
}

void LinkTraversalSystem::Physics(PhysicsContext&)
{
    CrossBodies();
    CrossRecordedSweeps();
    if (Host.Carry != nullptr)
        Host.Carry->FollowThroughLinks(Entities, Host.AtApertures != nullptr ? Host.AtApertures->Sweeps()
                                                                            : std::span<const BodySweep>{});
    Drain();
    RescueStranded();
}

void LinkTraversalSystem::CrossBodies()
{
    if (Host.AtApertures != nullptr)
    {
        CrossSweptBodies(Entities, *Host.AtApertures, BodyStats_);
        PublishCrossingPoints(Entities, *Host.AtApertures);
    }
    if (Host.Seats != nullptr)
        Host.Seats->FollowThroughLinks(Entities);
}

void LinkTraversalSystem::CrossRecordedSweeps()
{
    if (Host.Movers == nullptr || !Host.Movers->RecordsSweeps())
        return;
    // After Drive, outside its query: a crossing relocates. Nothing a crossing does records a sweep.
    for (const CharacterSweep& sweep : Host.Movers->RecordedSweeps())
    {
        const MovementIntent* intent = std::as_const(Entities).TryGetIfRegistered<MovementIntent>(sweep.Entity);
        AdvanceLinkCrossing(Entities, Host.Movers, sweep.Entity, sweep.From, sweep.To, {},
                            intent != nullptr ? intent->WishDir : Vec3d::Zero());
    }
    Host.Movers->ClearRecordedSweeps();
}

LinkTraversalSystem::Straddler& LinkTraversalSystem::Track(EntityId entity, LinkId link, DockSide on)
{
    const ResolvedLinks& links = Entities.GetResource<ResolvedLinks>();
    auto held = std::find_if(Straddlers_.begin(), Straddlers_.end(),
                             [&](const Straddler& straddler) { return straddler.Entity == entity; });
    if (held != Straddlers_.end() && held->Link != link)
    {
        Release(*held);
        Straddlers_.erase(held);
        held = Straddlers_.end();
    }
    if (held == Straddlers_.end())
    {
        Straddler fresh{ .Entity = entity, .Link = link, .On = on };
        WorldPartitionRuntime* partition = CurrentStreaming();
        if (partition != nullptr && partition->HasManifest())
        {
            // Physics on both zones while the capsule straddles; Logic too for a
            // character whose partition, and so whose logic, moves with it.
            ZoneParticipation minimum{ .Physics = true };
            minimum.Logic = Entities.GetEntityPartition(entity) != PersistentStoragePartition;
            const auto lease = [&](ZoneId zone) {
                if (!zone.IsValid() || partition->FindZone(zone) == nullptr)
                    return ParticipationLeaseId{};
                ++EnsureLinkCrossings(Entities).Stats.LeaseAcquisitions;
                return partition->AcquireParticipationLease(zone, minimum);
            };
            const LinkState* state = nullptr;
            for (const LinkState& candidate : links.States())
                if (candidate.Id == link)
                    state = &candidate;
            if (state != nullptr)
            {
                fresh.LeaseA = lease(state->ZoneA);
                if (state->ZoneB != state->ZoneA)
                    fresh.LeaseB = lease(state->ZoneB);
            }
        }
        Straddlers_.push_back(fresh);
        held = Straddlers_.end() - 1;
    }
    held->On = on;
    if (const ApertureFrame* frame = links.FrameOf(link, on))
        held->Frame = *frame;
    return *held;
}

WorldPartitionRuntime* LinkTraversalSystem::CurrentStreaming()
{
    WorldPartitionRuntime* partition = Host.Streaming ? Host.Streaming() : nullptr;
    const std::uint64_t epoch = partition != nullptr ? partition->Epoch() : 0;
    if (epoch == LeasedEpoch)
        return partition;
    // Leases name slots under the runtime and manifest that issued them; a new one owes none of them.
    for (Straddler& straddler : Straddlers_)
        straddler.LeaseA = straddler.LeaseB = ParticipationLeaseId{};
    LeasedEpoch = epoch;
    return partition;
}

void LinkTraversalSystem::Release(Straddler& straddler)
{
    WorldPartitionRuntime* partition = CurrentStreaming();
    for (ParticipationLeaseId* lease : { &straddler.LeaseA, &straddler.LeaseB })
    {
        if (partition != nullptr && lease->IsValid() && partition->ReleaseParticipationLease(*lease))
            ++EnsureLinkCrossings(Entities).Stats.LeaseReleases;
        *lease = ParticipationLeaseId{};
    }
}

void LinkTraversalSystem::Forget(EntityId entity)
{
    const auto held = std::find_if(Straddlers_.begin(), Straddlers_.end(),
                                   [&](const Straddler& straddler) { return straddler.Entity == entity; });
    if (held == Straddlers_.end())
        return;
    Release(*held);
    Straddlers_.erase(held);
}

void LinkTraversalSystem::PollLeases()
{
    WorldPartitionRuntime* partition = CurrentStreaming();
    if (partition == nullptr)
        return;
    for (Straddler& straddler : Straddlers_)
        for (ParticipationLeaseId* lease : { &straddler.LeaseA, &straddler.LeaseB })
        {
            if (!lease->IsValid())
                continue;
            switch (partition->LeaseState(*lease))
            {
            case ParticipationLeaseState::Invalid:
                ++EnsureLinkCrossings(Entities).Stats.LeasesLost;
                *lease = ParticipationLeaseId{};
                break;
            case ParticipationLeaseState::LoadFailed:
                if (!straddler.ReportedLoadFailure && Host.Log != nullptr)
                    Host.Log->Warn("link {}: a zone it joins failed to load; the crossing stays refused",
                                   LinkIdToString(straddler.Link));
                straddler.ReportedLoadFailure = true;
                break;
            case ParticipationLeaseState::Waiting:
            case ParticipationLeaseState::Honoured: break;
            }
        }
}

void LinkTraversalSystem::ResolveVanishedLinks()
{
    if (Straddlers_.empty())
        return;
    const ResolvedLinks* links = Entities.TryGetResource<ResolvedLinks>();
    for (std::size_t index = 0; index < Straddlers_.size();)
    {
        Straddler& straddler = Straddlers_[index];
        const bool alive = Entities.IsAlive(straddler.Entity);
        const ApertureFrame* frame = links != nullptr ? links->FrameOf(straddler.Link, straddler.On) : nullptr;
        if (alive && frame != nullptr && *frame == straddler.Frame)
        {
            ++index;
            continue;
        }
        const LinkCrossing* crossing = alive ? std::as_const(Entities).TryGet<LinkCrossing>(straddler.Entity) : nullptr;
        // Only a crossing still under way at this link: one that ended, or moved on, holds nothing here.
        if (crossing != nullptr && crossing->Phase != CrossingPhase::Clear && crossing->Link == straddler.Link)
        {
            PutInFrontOfTheWall(straddler);
            *Entities.TryGet<LinkCrossing>(straddler.Entity) = LinkCrossing{};
            ++EnsureLinkCrossings(Entities).Stats.ForcedTeardownResolutions;
        }
        Release(straddler);
        Straddlers_.erase(Straddlers_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

// On the side it was last judged at, never through a mapping that no longer resolves, and clear of
// the level's own geometry, which the opening no longer cuts.
void LinkTraversalSystem::PutInFrontOfTheWall(const Straddler& straddler)
{
    const Vec3d centre = CentreOf(Entities, straddler.Entity);
    const float ahead = ApertureSignedDistance(straddler.Frame, centre);
    const CharacterController* shape = Entities.IsRegistered<CharacterController>()
        ? std::as_const(Entities).TryGet<CharacterController>(straddler.Entity)
        : nullptr;
    const bool hasRoom = shape == nullptr || Host.Physics == nullptr
        || CharacterHasRoomAt(*Host.Physics, straddler.Entity, *shape, centre, StaticCollisionSource{});
    if (ahead >= ApertureTolerance::PlaneSide && hasRoom)
        return;
    const Vec3d onSide = ahead >= ApertureStandOff(straddler.Frame)
        ? centre
        : MovedToApertureStandOff(straddler.Frame, centre);
    const std::optional<Vec3d> roomy = shape != nullptr
        ? NearestRoomInFront(Host.Physics, straddler.Entity, *shape, straddler.Frame, GravityOf(Entities).Up, centre,
                             StaticCollisionSource{})
        : std::nullopt;
    const Vec3d clear = roomy.value_or(onSide);
    PlaceCharacterCentre(Entities, Host.Movers, straddler.Entity, clear, CharacterPlacement::Continuous);
}

void LinkTraversalSystem::MoveCrossed()
{
    LinkCrossings* crossings = Entities.TryGetResource<LinkCrossings>();
    if (crossings == nullptr || crossings->Transfers.empty())
        return;
    std::vector<ZoneTransferOutcome> outcomes(crossings->Transfers.size());
    Runtime.MoveEntitiesToZones(crossings->Transfers, outcomes);
    assert(std::ranges::all_of(outcomes, [](ZoneTransferOutcome outcome) { return outcome == ZoneTransferOutcome::Moved; })
           && "the admission checked this transfer");
    crossings->Transfers.clear();
}

void LinkTraversalSystem::Drain()
{
    MoveCrossed();
    LinkCrossings* crossings = Entities.TryGetResource<LinkCrossings>();
    if (crossings == nullptr)
        return;
    for (const LinkCrossingEvent& event : crossings->Events)
    {
        if (event.Origin == LinkCrossingOrigin::Replayed)
        {
            if (event.Kind == LinkCrossingEventKind::Committed)
                ReplayedArrivals.push_back(event);
            else if (event.Kind == LinkCrossingEventKind::Reconciled)
                FollowFocusAfterReplay(event.Entity);
            continue;
        }
        switch (event.Kind)
        {
        case LinkCrossingEventKind::OverlapBegan: (void)Track(event.Entity, event.Link, event.Entered); break;
        case LinkCrossingEventKind::Committed:
            Track(event.Entity, event.Link, OtherSide(event.Entered)).LastRefusal = CrossingRefusal::None;
            FollowFocus(event);
            Announce(event);
            break;
        case LinkCrossingEventKind::Held:
            Track(event.Entity, event.Link, event.Refusal == CrossingRefusal::ReverseBeforeClear
                                                ? OtherSide(event.Entered)
                                                : event.Entered)
                .LastRefusal = event.Refusal;
            if (event.Refusal == CrossingRefusal::ReverseBeforeClear)
                ReportReverseHeld(event);
            else if (event.Refusal == CrossingRefusal::ExitBlocked)
                ReportExitBlocked(event);
            break;
        case LinkCrossingEventKind::BackedOut:
        case LinkCrossingEventKind::Cleared:
        case LinkCrossingEventKind::Abandoned: Forget(event.Entity); break;
        case LinkCrossingEventKind::CentreBehind: ReportCentreBehind(event); break;
        case LinkCrossingEventKind::Reconciled: break;
        }
    }
    crossings->Events.clear();
    ReplayedArrivals.clear();

    // A relocation from elsewhere ends a crossing without an event.
    for (std::size_t index = 0; index < Straddlers_.size();)
    {
        const LinkCrossing* crossing = std::as_const(Entities).TryGet<LinkCrossing>(Straddlers_[index].Entity);
        if (crossing != nullptr && crossing->Phase != CrossingPhase::Clear && crossing->Link == Straddlers_[index].Link)
        {
            ++index;
            continue;
        }
        Release(Straddlers_[index]);
        Straddlers_.erase(Straddlers_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

void LinkTraversalSystem::RescueStranded()
{
    if (Straddlers_.empty() || !IsSimulationAuthority(Entities) || !Entities.IsRegistered<CharacterController>())
        return;
    for (Straddler& straddler : Straddlers_)
    {
        const LinkCrossing* crossing = std::as_const(Entities).TryGet<LinkCrossing>(straddler.Entity);
        const Vec3d centre = CentreOf(Entities, straddler.Entity);
        const bool stranded = crossing != nullptr && crossing->Phase == CrossingPhase::Overlapping
            && crossing->Link == straddler.Link && crossing->Refusal == CrossingRefusal::None
            && ApertureSignedDistance(straddler.Frame, centre) < -ApertureTolerance::PlaneSide;
        straddler.TicksBehind = stranded ? straddler.TicksBehind + 1 : 0;
        if (straddler.TicksBehind < StrandedTicks)
            continue;
        straddler.TicksBehind = 0;
        const CharacterController* shape = std::as_const(Entities).TryGet<CharacterController>(straddler.Entity);
        if (shape == nullptr)
            continue;
        const std::optional<Vec3d> roomy = NearestRoomInFront(
            Host.Physics, straddler.Entity, *shape, straddler.Frame, GravityOf(Entities).Up, centre,
            StaticCollisionAt(Host.Movers, straddler.Link, straddler.On).value_or(StaticCollisionSource{}));
        if (roomy)
        {
            PlaceCharacterCentre(Entities, Host.Movers, straddler.Entity, *roomy, CharacterPlacement::Continuous);
            ++EnsureLinkCrossings(Entities).Stats.Rescues;
        }
        ReportRescue(straddler, roomy.has_value());
    }
}

void LinkTraversalSystem::FollowFocus(const LinkCrossingEvent& commit)
{
    WorldPartitionRuntime* partition = CurrentStreaming();
    if (partition == nullptr || !partition->HasManifest() || partition->FindZone(commit.Destination) == nullptr)
        return;
    if (const std::optional<FocusSourceId> source = FocusSourceFollowing(Entities, commit.Entity))
        (void)partition->RelocateFocus(*source, commit.Destination, commit.Centre);
}

void LinkTraversalSystem::FollowFocusAfterReplay(EntityId entity)
{
    WorldPartitionRuntime* partition = CurrentStreaming();
    const std::optional<FocusSourceId> source = FocusSourceFollowing(Entities, entity);
    if (partition == nullptr || !partition->HasManifest() || !source || !Entities.IsAlive(entity))
        return;
    const Vec3d centre = CentreOf(Entities, entity);
    const LinkCrossing* crossing = std::as_const(Entities).TryGet<LinkCrossing>(entity);
    const ResolvedLinks* links = Entities.TryGetResource<ResolvedLinks>();
    const ResolvedLink* link =
        crossing != nullptr && crossing->Phase != CrossingPhase::Clear && links != nullptr ? links->Find(crossing->Link)
                                                                                          : nullptr;
    std::optional<ZoneId> zone;
    if (link != nullptr)
    {
        zone = CrossingApertureSide(*crossing) == DockSide::A ? link->ZoneA : link->ZoneB;
    }
    for (auto arrival = ReplayedArrivals.rbegin(); !zone && arrival != ReplayedArrivals.rend(); ++arrival)
        if (arrival->Entity == entity)
            zone = arrival->Destination;
    if (!zone)
    {
        // Overlapping bounds could name a zone on neither side of the link.
        const ZoneContainmentResult at = partition->ResolveZoneAt(centre, partition->FocusZone(*source));
        if (at.Ambiguous && at.Chosen != partition->FocusZone(*source))
            ++EnsureLinkCrossings(Entities).Stats.AmbiguousFocusAfterReplay;
        if (!at.Ambiguous && at.Chosen.IsValid())
            zone = at.Chosen;
    }
    if (zone && partition->FocusZone(*source) != *zone)
        (void)partition->RelocateFocus(*source, *zone, centre);
}

bool LinkTraversalSystem::ReportedApertures::Named(ApertureReport report, LinkId link, DockSide side) const
{
    return std::ranges::find(Entries, Entry{ report, link, side }) != Entries.end();
}

void LinkTraversalSystem::ReportedApertures::Name(ApertureReport report, LinkId link, DockSide side)
{
    Entries.push_back(Entry{ report, link, side });
}

bool LinkTraversalSystem::ReportedApertures::First(ApertureReport report, LinkId link, DockSide side)
{
    if (Named(report, link, side))
        return false;
    Name(report, link, side);
    return true;
}

void LinkTraversalSystem::ReportCentreBehind(const LinkCrossingEvent& event)
{
    if (!Reported.First(ApertureReport::CentreBehind, event.Link, event.Entered) || Host.Log == nullptr)
        return;
    Host.Log->Warn("link {} aperture {}: a character's centre went behind the entry plane outside the rectangle it "
                   "fits while overlapping; the aperture may be inset from its opening",
                   LinkIdToString(event.Link), SideName(event.Entered));
}

void LinkTraversalSystem::ReportReverseHeld(const LinkCrossingEvent& event)
{
    const DockSide exit = OtherSide(event.Entered);
    if (!Reported.First(ApertureReport::ReverseHeld, event.Link, exit) || Host.Log == nullptr)
        return;
    const CharacterController* shape =
        Entities.IsRegistered<CharacterController>() ? Entities.TryGet<CharacterController>(event.Entity) : nullptr;
    const float clear = (shape != nullptr ? shape->Radius : 0.0f) + ApertureTolerance::ClearHysteresis;
    Host.Log->Warn("link {} aperture {}: a character that just came out of it went back behind it outside the "
                   "rectangle it fits; it is held on the plane until its centre is {:.2f} m out in front",
                   LinkIdToString(event.Link), SideName(exit), clear);
}

void LinkTraversalSystem::ReportExitBlocked(const LinkCrossingEvent& event)
{
    if (!Reported.First(ApertureReport::ExitBlocked, event.Link, event.Entered) || Host.Log == nullptr)
        return;
    Host.Log->Warn("link {} aperture {}: a character's capsule would not have room where it comes out of aperture {}; "
                   "it is held in front of the plane until the exit clears",
                   LinkIdToString(event.Link), SideName(event.Entered), SideName(OtherSide(event.Entered)));
}

void LinkTraversalSystem::ReportRescue(const Straddler& straddler, bool moved)
{
    if (!Reported.First(ApertureReport::Rescue, straddler.Link, straddler.On) || Host.Log == nullptr)
        return;
    if (moved)
        Host.Log->Warn("link {} aperture {}: a character stood behind the plane in the rim band for {} ticks; it was "
                       "moved out in front, where its capsule has room",
                       LinkIdToString(straddler.Link), SideName(straddler.On), StrandedTicks);
    else
        Host.Log->Warn("link {} aperture {}: a character stood behind the plane in the rim band for {} ticks, and no "
                       "pose in front had room for its capsule; it was left where it stands",
                       LinkIdToString(straddler.Link), SideName(straddler.On), StrandedTicks);
}

void LinkTraversalSystem::Announce(const LinkCrossingEvent& commit)
{
    const ResolvedLinks* links = Entities.TryGetResource<ResolvedLinks>();
    const ResolvedLink* link = links != nullptr ? links->Find(commit.Link) : nullptr;
    if (Host.Responses != nullptr && link != nullptr)
        DeliverLinkCrossed(*Host.Responses, *link, commit.Entity);
}

void DeliverLinkCrossed(ResponsesSystem& responses, const ResolvedLink& link, EntityId instigator)
{
    (void)responses.Deliver(link.ApertureA, LinkCrossed{ .Instigator = instigator });
    (void)responses.Deliver(link.ApertureB, LinkCrossed{ .Instigator = instigator });
}

void LinkTraversalSystem::Draw()
{
    const bool draw = ReadCVarBool(Host.Console, kDebugDrawCVar, false);
    if (!draw && !Drawing)
        return;
    if (!Entities.HasResource<DebugLineChannels>())
        Entities.AddResource<DebugLineChannels>();
    DebugLineChannels& channels = Entities.GetResource<DebugLineChannels>();
    DebugLineList& lines = channels.Lines(channels.Channel(kDebugChannel));
    lines.Clear();
    Drawing = draw;
    if (!draw)
        return;
    for (const Straddler& straddler : Straddlers_)
    {
        const LinkCrossing* crossing = Entities.TryGet<LinkCrossing>(straddler.Entity);
        const CharacterController* shape =
            Entities.IsRegistered<CharacterController>() ? Entities.TryGet<CharacterController>(straddler.Entity)
                                                         : nullptr;
        if (crossing == nullptr || shape == nullptr)
            continue;
        const ApertureFrame& frame = straddler.Frame;
        const Vec3d centre = CentreOf(Entities, straddler.Entity);
        const float halfSegment = CapsuleHalfSegment(*shape);
        const ApertureInterval reach = CapsuleSupportInterval(frame, centre - Vec3d::Up() * halfSegment,
                                                              centre + Vec3d::Up() * halfSegment, shape->Radius);
        const float ahead = ApertureSignedDistance(frame, centre);
        const Vec4& color = crossing->Phase == CrossingPhase::Committed ? kCommittedColor : kOverlappingColor;
        lines.AddOnTop(centre + frame.Normal * (reach.Near - ahead), centre + frame.Normal * (reach.Far - ahead),
                       color);
        AppendMarker(lines, centre - frame.Normal * ahead, kMarkerSize, color);
        if (straddler.LastRefusal == CrossingRefusal::None)
            continue;
        const Vec3d right = frame.Right * frame.HalfExtents.X;
        const Vec3d up = frame.Up * frame.HalfExtents.Y;
        const Vec3d corners[] = { frame.Origin - right - up, frame.Origin + right - up, frame.Origin + right + up,
                                  frame.Origin - right + up };
        for (int corner = 0; corner < 4; ++corner)
            lines.AddOnTop(corners[corner], corners[(corner + 1) % 4], kRefusedColor);
    }
}
