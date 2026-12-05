#include <zone/ZoneHunting.h>

#include <core/logging/Logger.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <net/NetReplicationComponents.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/held/HeldRecordForms.h>
#include <world/held/HeldRecords.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentIdMint.h>
#include <world/relocation/Relocation.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHierarchy.h>
#include <zone/DockRoute.h>
#include <zone/KeptWithZone.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldPartitionIndex.h>
#include <zone/WorldPartitionRuntime.h>
#include <zone/ZoneHunt.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZonePlacement.h>
#include <zone/ZoneRules.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <algorithm>
#include <string>
#include <utility>

namespace
{
    // Hops one hunt may make in one frame; a hunt with more waits for the next.
    constexpr int kMaxHopsPerAdvance = 8;

    struct Hunter
    {
        EntityId Entity;
        PersistentEntityId Id;
        float Speed = 0.0f;
    };

    // A `whole` member keeps its place in its record under LocalTransform's serializer key.
    std::string_view WholeTransformKey(const ComponentSerializerRegistry& serializers)
    {
        const IComponentSerializer* transform = serializers.FindByType(ResolveComponentTypeId<LocalTransform>());
        return transform != nullptr ? transform->JsonKey() : std::string_view{};
    }

    // Each authored part is at home here or held here, so the zone writes it; a run-time part is kept on starting.
    bool KeepsItsParts(const World& world, const ZoneStateStore& store, ZoneStateScope scope,
                       std::span<const EntityId> parts)
    {
        return std::ranges::all_of(parts, [&](EntityId part) {
            const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(part);
            return id == nullptr || !IsAuthoredPersistentEntityId(id->Id) || store.IsAuthoredBy(scope, id->Id)
                || store.MovedMemberOf(scope, id->Id).has_value();
        });
    }

    // The hunter and every member of `holder` whose parents lead to it.
    std::vector<PersistentEntityId> PartyOf(const ZoneStateStore& store, ZoneStateScope holder, PersistentEntityId hunter)
    {
        std::vector<std::pair<PersistentEntityId, PersistentEntityId>> parented;
        for (const GainedEntityState& member : store.GainedOf(holder))
            if (member.Member.Form == kMovedGainedForm && member.Id.IsValid())
                if (const std::optional<MovedGainedMember> moved = DecodeMovedGainedMember(member.Member.Payload);
                    moved.has_value() && moved->Parent.has_value())
                    parented.emplace_back(member.Id, *moved->Parent);
        std::vector<PersistentEntityId> party{ hunter };
        for (std::size_t grew = 1; grew > 0;)
        {
            grew = 0;
            for (const auto& [child, parent] : parented)
                if (std::ranges::find(party, parent) != party.end() && std::ranges::find(party, child) == party.end())
                {
                    party.push_back(child);
                    ++grew;
                }
        }
        return party;
    }

    // The records `holder` holds for the party, and what those hold.
    std::vector<PersistentEntityId> HeldByParty(const ZoneStateStore& store, ZoneStateScope holder,
                                                std::span<const PersistentEntityId> party,
                                                const ComponentSerializerRegistry& serializers)
    {
        std::vector<std::pair<PersistentEntityId, PersistentEntityId>> records;
        for (const ZoneListEntity& record : store.HeldOf(holder))
            records.emplace_back(record.Id, SavedHolderOf(record, serializers));
        std::vector<PersistentEntityId> holders(party.begin(), party.end());
        std::vector<PersistentEntityId> carried;
        for (std::size_t grew = 1; grew > 0;)
        {
            grew = 0;
            for (const auto& [record, by] : records)
                if (std::ranges::find(holders, by) != holders.end() && std::ranges::find(carried, record) == carried.end())
                {
                    carried.push_back(record);
                    holders.push_back(record);
                    ++grew;
                }
        }
        return carried;
    }

    const DockEndpoint* FindDock(const WorldPartitionIndex& index, ZoneId zone, DockId dock)
    {
        const std::span<const DockEndpoint> docks = index.DocksFrom(zone);
        const auto found = std::ranges::find(docks, dock, &DockEndpoint::Id);
        return found != docks.end() ? &*found : nullptr;
    }

    void FocusSubjects(const World& world, std::vector<EntityId>& out)
    {
        const ZonePlacement* placement = world.TryGetResource<ZonePlacement>();
        if (placement != nullptr && placement->FocusSubjects)
            placement->FocusSubjects(out);
        else
            out.clear();
    }

    std::optional<FocusSourceId> SourceFollowing(const World& world, EntityId subject)
    {
        const ZonePlacement* placement = world.TryGetResource<ZonePlacement>();
        return placement != nullptr && placement->SourceFollowing ? placement->SourceFollowing(subject) : std::nullopt;
    }

    // A hunter made again from a record its form could not mark replicated (a kept one written whole).
    void KeepReplicated(World& world, EntityId hunter, const HuntingZoneEntry& hunt)
    {
        if (hunt.Replicated && world.IsAlive(hunter) && world.IsRegistered<NetReplicated>()
            && !world.HasComponent<NetReplicated>(hunter))
            world.AddComponent<NetReplicated>(hunter);
    }

    EntityId Resolve(const World& world, PersistentEntityId id)
    {
        const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
        const EntityId entity = identities != nullptr && id.IsValid() ? identities->TryResolve(id) : EntityId{};
        return world.IsAlive(entity) ? entity : EntityId{};
    }

    enum class QuarryState : std::uint8_t
    {
        Found,
        // Not alive while no focus has a subject either, as while a restored body is still spawning.
        Awaited,
        // Not alive while some focus has a subject: it left, or was made anew with another identity.
        Gone,
    };

    struct QuarryAt
    {
        QuarryState State = QuarryState::Awaited;
        EntityId Entity;
        ZoneId Zone;
    };

    // The quarry by its identity, in the zone the shared zone rule (zone/ZonePlacement.h) puts it in, else
    // the zone of the focus that follows it.
    QuarryAt FindQuarry(const RuntimeWorld& runtime, const WorldPartitionRuntime& partition, PersistentEntityId quarry,
                        std::vector<EntityId>& subjects)
    {
        const World& world = runtime.Entities();
        const EntityId entity = Resolve(world, quarry);
        if (!entity.IsValid())
        {
            FocusSubjects(world, subjects);
            const bool anySubject =
                std::ranges::any_of(subjects, [&](EntityId subject) { return world.IsAlive(subject); });
            return QuarryAt{ anySubject ? QuarryState::Gone : QuarryState::Awaited, {}, {} };
        }
        const WorldTransform* at = world.TryGet<WorldTransform>(entity);
        ZoneId zone;
        if (const std::optional<StoragePartitionId> held =
                ZonePartitionOf(world, entity, at != nullptr ? at->Value.Position : Vec3d::Zero()))
            if (const RuntimeZoneRecord* record = runtime.FindPartition(*held))
                zone = record->Id;
        if (!zone.IsValid())
            if (const std::optional<FocusSourceId> source = SourceFollowing(world, entity))
                zone = partition.FocusZone(*source);
        return QuarryAt{ zone.IsValid() ? QuarryState::Found : QuarryState::Awaited, entity, zone };
    }

    // The loaded level: its world scene's, else that of a resident zone, since a world need not have a scene.
    ZoneStateLevelId LoadedLevelOf(const RuntimeWorld& runtime, std::vector<ZoneId>& resident)
    {
        if (const ZoneStateLevelId level = runtime.PersistentStateScope().Level; level.IsValid())
            return level;
        resident.clear();
        runtime.AppendResidentZones(resident);
        for (const ZoneId zone : resident)
            if (const RuntimeZoneRecord* record = runtime.FindZone(zone); record != nullptr && record->StateScope.IsValid())
                return record->StateScope.Level;
        return {};
    }

    void HandOff(World& world, const ZoneRules* rules, EntityId hunter, EntityId quarry)
    {
        if (rules == nullptr || !quarry.IsValid())
            return;
        for (const ZoneHuntHandOffFn tell : rules->HuntHandOff.Ordered())
            if (tell(world, hunter, quarry))
                return;
    }
}

struct ZoneHuntTravel::Step
{
    RuntimeWorld& Runtime;
    const WorldPartitionRuntime& Partition;
    ZoneStateStore& Store;
    const ZoneStateSerialization& Serialization;
    const ZoneRules* Rules = nullptr;
    const Logger* Log = nullptr;
};

void ZoneHuntTravel::Start(RuntimeWorld& runtime, const WorldPartitionRuntime&,
                           std::span<const ZoneResidencyChange> changes, const Logger* log)
{
    World& world = runtime.Entities();
    ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
    if (store == nullptr || !IsSimulationAuthority(world) || !world.IsRegistered<ZoneHunt>())
        return;
    const ZoneRules* rules = world.TryGetResource<ZoneRules>();
    std::vector<Hunter> hunters;
    std::vector<EntityId> parents;
    std::vector<EntityId> family;
    for (const ZoneResidencyChange& change : changes)
    {
        const RuntimeZoneRecord* zone = change.Kind == ZoneResidencyChangeKind::Detaching
            ? runtime.FindPartition(change.Partition)
            : nullptr;
        if (zone == nullptr || !zone->CapturedAtDetach || !zone->StateScope.IsValid())
            continue;
        const ZoneStateScope scope = zone->StateScope;
        hunters.clear();
        StoragePartitionSet detaching;
        detaching.Add(change.Partition);
        Query<Read<ZoneHunt>> query(world);
        query.ForEachChunkIn(detaching, [&](auto& view) {
            const auto hunts = view.template Read<ZoneHunt>();
            for (std::uint32_t row = 0; row < view.Count(); ++row)
            {
                const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(view.Entity(row));
                hunters.push_back(Hunter{ view.Entity(row), id != nullptr ? id->Id : PersistentEntityId{}, hunts[row].Speed });
            }
        });
        if (hunters.empty())
            continue;
        // A child is in its parent's partition, so the detaching one holds every hunter's children.
        parents.clear();
        if (world.IsRegistered<Parent>())
        {
            Query<Read<Parent>> children(world);
            children.ForEachChunkIn(detaching, [&](auto& view) {
                for (const Parent& parent : view.template Read<Parent>())
                    parents.push_back(parent.Entity);
            });
            std::ranges::sort(parents);
        }
        FocusSubjects(world, Subjects);
        for (const Hunter& hunter : hunters)
        {
            const auto refuse = [&](std::string_view why) {
                if (log != nullptr)
                    log->Warn("zone hunt: {} does not hunt from zone {}: {}", PersistentEntityIdToString(hunter.Id),
                              ZoneIdToString(scope.Zone), why);
            };
            const std::optional<MovedMemberState> held = store->MovedMemberOf(scope, hunter.Id);
            const bool atHome = !held.has_value() && store->IsAuthoredBy(scope, hunter.Id);
            if (world.IsRegistered<Parent>() && world.HasComponent<Parent>(hunter.Entity))
            {
                refuse("it is a child, which goes where its parent goes");
                continue;
            }
            if (!hunter.Id.IsValid() || !KeepsLevelState(world)
                || (!held && !atHome && !IsKeptWithZone(world, hunter.Entity)))
            {
                refuse("nothing keeps its record while its zone is away");
                continue;
            }
            const ZoneStateForgetting forgotten = held.has_value() ? held->Forgotten
                : atHome                                           ? store->ForgettingOf(scope, hunter.Id)
                                                                   : ForgettingOfKept(world, hunter.Entity);
            if (forgotten == ZoneStateForgetting::AtDetach)
            {
                refuse("its lifetime is at_detach, so its record goes when its zone unloads");
                continue;
            }
            const ZoneHunterTraits traits =
                rules != nullptr ? rules->HunterTraits.FirstAnswer(world, hunter.Entity).value_or(ZoneHunterTraits{})
                                 : ZoneHunterTraits{};
            const float speed = hunter.Speed > 0.0f ? hunter.Speed : traits.Speed;
            if (!(speed > 0.0f))
            {
                refuse("its speed is not positive, and nothing says how fast it moves");
                continue;
            }
            family.clear();
            if (std::ranges::binary_search(parents, hunter.Entity))
            {
                family = RootAndDescendants(world, std::span(&hunter.Entity, 1));
                family.erase(family.begin());
            }
            if (!KeepsItsParts(world, *store, scope, family))
            {
                refuse("a part of it is authored by another zone and not held here, so nothing can carry it");
                continue;
            }
            const EntityId named =
                rules != nullptr ? rules->HuntQuarry.FirstAnswer(world, hunter.Entity, Subjects).value_or(EntityId{})
                                 : EntityId{};
            PersistentEntityId quarry =
                SourceFollowing(world, named).has_value() ? EnsurePersistentId(world, named) : PersistentEntityId{};
            if (!quarry.IsValid())
                if (const HuntingZoneEntry* underway = store->HuntOf(scope, hunter.Id))
                    quarry = underway->Quarry;
            if (!quarry.IsValid())
            {
                if (log != nullptr)
                    log->Info("zone hunt: {} does not hunt from zone {}: its quarry rule names no focus's subject",
                              PersistentEntityIdToString(hunter.Id), ZoneIdToString(scope.Zone));
                continue;
            }
            if (atHome)
                store->HoldAtHome(scope, hunter.Id);
            LeaveAuthoredHeldRecords(world, hunter.Entity);
            for (const EntityId part : family)
            {
                const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(part);
                if (id != nullptr && IsAuthoredPersistentEntityId(id->Id))
                {
                    if (!store->MovedMemberOf(scope, id->Id).has_value())
                        store->HoldAtHome(scope, id->Id);
                }
                else if (!IsKeptWithZone(world, part))
                    (void)KeepWithZone(world, part);
                LeaveAuthoredHeldRecords(world, part);
            }
            const WorldTransform* stands = world.TryGet<WorldTransform>(hunter.Entity);
            store->RecordHunt(scope,
                              HuntingZoneEntry{ .Id = hunter.Id,
                                                .Next = {},
                                                .SecondsLeft = 0.0f,
                                                .Speed = speed,
                                                .Lift = traits.Lift,
                                                .Profile = traits.Profile,
                                                .Quarry = quarry,
                                                .Position = stands != nullptr ? stands->Value.Position : Vec3d::Zero(),
                                                .Replicated = world.IsRegistered<NetReplicated>()
                                                    && world.HasComponent<NetReplicated>(hunter.Entity) },
                              forgotten);
            ++Total.Started;
        }
    }
}

void ZoneHuntTravel::Advance(RuntimeWorld& runtime, const WorldPartitionRuntime& partition, std::uint64_t tick,
                             double tickSeconds, const Logger* log)
{
    const double elapsed = LastTick.has_value() && tick >= *LastTick ? static_cast<double>(tick - *LastTick) * tickSeconds
                                                                     : 0.0;
    LastTick = tick;
    World& world = runtime.Entities();
    ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
    const ZoneStateSerialization* serialization = world.TryGetResource<ZoneStateSerialization>();
    if (store == nullptr || serialization == nullptr || serialization->Serializers == nullptr
        || serialization->Context == nullptr || !IsSimulationAuthority(world))
        return;
    const ZoneStateLevelId level = LoadedLevelOf(runtime, Resident);
    if (!level.IsValid())
        return;
    store->HuntsOf(level, Hunts);
    const Step step{ runtime, partition, *store, *serialization, world.TryGetResource<ZoneRules>(), log };
    for (const auto& [at, hunt] : Hunts)
    {
        if (const EntityId live = Resolve(world, hunt.Id); live.IsValid())
            AdvanceLive(step, at, hunt, live, elapsed);
        else if (runtime.FindZone(at.Zone) == nullptr)
            AdvanceRecord(step, at, hunt, elapsed);
    }
}

bool ZoneHuntTravel::QuarryZone(const Step& step, ZoneStateScope at, const HuntingZoneEntry& hunt, ZoneId& zone)
{
    const QuarryAt quarry = FindQuarry(step.Runtime, step.Partition, hunt.Quarry, Subjects);
    if (quarry.State == QuarryState::Gone)
    {
        if (step.Log != nullptr)
            step.Log->Info("zone hunt: {}'s quarry {} is gone, so its hunt ends with it in zone {}",
                           PersistentEntityIdToString(hunt.Id), PersistentEntityIdToString(hunt.Quarry),
                           ZoneIdToString(at.Zone));
        step.Store.ForgetHunt(at, hunt.Id);
        return false;
    }
    zone = quarry.Zone;
    return true;
}

void ZoneHuntTravel::Arrive(const Step& step, ZoneStateScope at, const HuntingZoneEntry& hunt, EntityId live)
{
    step.Store.ForgetHunt(at, hunt.Id);
    KeepReplicated(step.Runtime.Entities(), live, hunt);
    HandOff(step.Runtime.Entities(), step.Rules,
            live, FindQuarry(step.Runtime, step.Partition, hunt.Quarry, Subjects).Entity);
}

void ZoneHuntTravel::AdvanceLive(const Step& step, ZoneStateScope at, HuntingZoneEntry hunt, EntityId live,
                                 double elapsed)
{
    World& world = step.Runtime.Entities();
    KeepReplicated(world, live, hunt);
    const RuntimeZoneRecord* zone = step.Runtime.FindPartition(world.GetEntityPartition(live));
    if (zone == nullptr || zone->Participation.Logic)
    {
        Arrive(step, at, hunt, live);
        return;
    }
    const ZoneStateForgetting forgotten = step.Store.HuntForgetting(at, hunt.Id);
    if (zone->Id != at.Zone)
    {
        step.Store.ForgetHunt(at, hunt.Id);
        at = ZoneStateScope{ at.Level, zone->Id };
        hunt.Next = {};
        hunt.SecondsLeft = 0.0f;
    }
    const WorldTransform* stands = world.TryGet<WorldTransform>(live);
    const Vec3d position = stands != nullptr ? stands->Value.Position : hunt.Position;
    const WorldPartitionIndex& index = step.Partition.Index();
    if (!hunt.Next.IsValid())
    {
        ZoneId goal;
        if (!QuarryZone(step, at, hunt, goal))
            return;
        const DockEndpoint* dock =
            goal.IsValid() ? FirstDockToward(step.Partition.Manifest(), index, at.Zone, goal) : nullptr;
        if (dock != nullptr)
        {
            hunt.Next = dock->Id;
            hunt.SecondsLeft = Vec3d::Distance(position, dock->Frame.Origin) / hunt.Speed;
        }
    }
    else
        hunt.SecondsLeft = std::max(0.0f, hunt.SecondsLeft - static_cast<float>(elapsed));
    const DockEndpoint* dock = hunt.Next.IsValid() ? FindDock(index, at.Zone, hunt.Next) : nullptr;
    const RuntimeZoneRecord* beyond = dock != nullptr ? step.Runtime.FindZone(dock->OtherZone) : nullptr;
    // It waits at the dock until the zone beyond is resident.
    if (hunt.SecondsLeft > 0.0f || beyond == nullptr || beyond->State != RuntimeZoneLoadState::Resident)
    {
        step.Store.RecordHunt(at, hunt, forgotten);
        return;
    }
    const Vec3d landing = LandingBeyond(step, *dock, hunt, dock->Frame.Origin);
    const ZoneTransfer transfer{ live, beyond->Id };
    ZoneTransferOutcome outcome = ZoneTransferOutcome::Moved;
    step.Runtime.MoveEntitiesToZones(std::span(&transfer, 1), std::span(&outcome, 1));
    step.Store.ForgetHunt(at, hunt.Id);
    if (outcome != ZoneTransferOutcome::Moved)
    {
        if (step.Log != nullptr)
            step.Log->Warn("zone hunt: {} cannot go on into zone {}, so its hunt ends in zone {}",
                           PersistentEntityIdToString(hunt.Id), ZoneIdToString(beyond->Id), ZoneIdToString(at.Zone));
        return;
    }
    (void)PlaceEntity(world, live, landing);
    ++Total.Hops;
    at = ZoneStateScope{ at.Level, beyond->Id };
    hunt.Next = {};
    hunt.Position = landing;
    if (beyond->Participation.Logic)
        Arrive(step, at, hunt, live);
    else
        step.Store.RecordHunt(at, hunt, forgotten);
}

Vec3d ZoneHuntTravel::LandingBeyond(const Step& step, const DockEndpoint& dock, const HuntingZoneEntry& hunt,
                                    const Vec3d& fallback) const
{
    return step.Rules != nullptr
        ? step.Rules->Landing.FirstAnswer(step.Runtime, dock, ZoneHunterTraits{ hunt.Profile, hunt.Lift }).value_or(fallback)
        : fallback;
}

void ZoneHuntTravel::AdvanceRecord(const Step& step, ZoneStateScope at, HuntingZoneEntry hunt, double elapsed)
{
    World& world = step.Runtime.Entities();
    ZoneStateStore& store = step.Store;
    const ComponentSerializerRegistry& serializers = *step.Serialization.Serializers;
    const ZoneStateForgetting forgotten = store.HuntForgetting(at, hunt.Id);
    double budget = elapsed;
    for (int hop = 0; hop < kMaxHopsPerAdvance; ++hop)
    {
        if (!hunt.Next.IsValid())
        {
            ZoneId goal;
            if (!QuarryZone(step, at, hunt, goal))
                return;
            const DockEndpoint* dock =
                goal.IsValid() ? FirstDockToward(step.Partition.Manifest(), step.Partition.Index(), at.Zone, goal) : nullptr;
            if (dock == nullptr)
                break;
            hunt.Next = dock->Id;
            hunt.SecondsLeft += Vec3d::Distance(hunt.Position, dock->Frame.Origin) / hunt.Speed;
        }
        if (hunt.SecondsLeft > budget)
        {
            hunt.SecondsLeft -= static_cast<float>(budget);
            break;
        }
        budget -= hunt.SecondsLeft;
        hunt.SecondsLeft = 0.0f;
        const DockEndpoint* dock = FindDock(step.Partition.Index(), at.Zone, hunt.Next);
        hunt.Next = {};
        if (dock == nullptr)
            continue;
        const GainedEntityState* recorded = store.GainedMemberOf(at, hunt.Id);
        if (recorded == nullptr)
        {
            if (step.Log != nullptr)
                step.Log->Warn("zone hunt: {}'s record is no longer in zone {}, so its hunt ends",
                               PersistentEntityIdToString(hunt.Id), ZoneIdToString(at.Zone));
            store.ForgetHunt(at, hunt.Id);
            return;
        }
        // With no landing rule to ask, it stands where it went through, turned as it was.
        Transform3f landing =
            GainedMemberPlace(recorded->Member, WholeTransformKey(serializers)).value_or(Transform3f::Identity());
        landing.Position = LandingBeyond(step, *dock, hunt, dock->Frame.Origin);
        std::optional<GainedZoneMember> arriving =
            WithGainedMemberPlace(recorded->Member, landing, WholeTransformKey(serializers));
        const ZoneStateScope next{ at.Level, dock->OtherZone };
        store.ForgetHunt(at, hunt.Id);
        // Its party and what they hold go only once the hunter itself has, so a failed move splits nothing.
        Party = PartyOf(store, at, hunt.Id);
        const std::vector<PersistentEntityId> held = HeldByParty(store, at, Party, serializers);
        if (!arriving.has_value() || !store.MoveMember(at, next, hunt.Id, std::move(*arriving)))
        {
            if (step.Log != nullptr)
                step.Log->Error("zone hunt: {}'s record in zone {} does not say where it stands, so its hunt ends",
                                PersistentEntityIdToString(hunt.Id), ZoneIdToString(at.Zone));
            return;
        }
        store.MoveHeld(at, next, held);
        for (std::size_t part = 1; part < Party.size(); ++part)
            if (const GainedEntityState* carried = store.GainedMemberOf(at, Party[part]))
                (void)store.MoveMember(at, next, Party[part], carried->Member);
        ++Total.Hops;
        at = next;
        hunt.Position = landing.Position;
        const RuntimeZoneRecord* zone = step.Runtime.FindZone(at.Zone);
        if (zone == nullptr)
            continue;
        if (zone->State == RuntimeZoneLoadState::Resident)
        {
            if (!MakeZoneGainedMembers(world, zone->Partition, at, Party, serializers, *step.Serialization.Context))
            {
                if (step.Log != nullptr)
                    step.Log->Error("zone hunt: {} reached zone {} and was not made there",
                                    PersistentEntityIdToString(hunt.Id), ZoneIdToString(at.Zone));
                return;
            }
            ++Total.Arrived;
            // Made where nothing thinks, it goes on live; a zone that thinks ends the hunt.
            if (const EntityId live = Resolve(world, hunt.Id); live.IsValid() && zone->Participation.Logic)
            {
                Arrive(step, at, hunt, live);
                return;
            }
        }
        // A zone loading makes it at import.
        store.RecordHunt(at, hunt, forgotten);
        return;
    }
    store.RecordHunt(at, hunt, forgotten);
}

ZoneHuntTravel& EnsureZoneHuntTravel(World& world)
{
    return world.HasResource<ZoneHuntTravel>() ? world.GetResource<ZoneHuntTravel>()
                                               : world.AddResource<ZoneHuntTravel>();
}
