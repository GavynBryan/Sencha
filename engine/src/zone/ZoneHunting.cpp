#include <zone/ZoneHunting.h>

#include <core/logging/Logger.h>
#include <core/serialization/Serialize.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/MathSchemas.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/held/HeldRecordForms.h>
#include <world/held/HeldRecords.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHierarchy.h>
#include <zone/DockRoute.h>
#include <zone/KeptWithZone.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldPartitionIndex.h>
#include <zone/WorldPartitionRuntime.h>
#include <zone/ZoneCrossingRules.h>
#include <zone/ZoneHunt.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZonePlacement.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <algorithm>
#include <string>
#include <utility>

namespace
{
    // How far past a dock's plane a hunter arrives.
    constexpr float kLandingStep = 1.0f;
    // Hops one hunt may make in one frame; a hunt with more waits for the next.
    constexpr int kMaxHopsPerAdvance = 8;

    struct Hunter
    {
        EntityId Entity;
        PersistentEntityId Id;
        float Speed = 0.0f;
        float Lift = 0.0f;
    };

    // The capsule a character's mover registers (ZoneCrossingRules) puts its root this far above its feet.
    void FindLifts(World& world, const StoragePartitionSet& partition, std::span<Hunter> hunters)
    {
        const ZoneCrossingRules* rules = world.TryGetResource<ZoneCrossingRules>();
        if (rules == nullptr || !world.IsRegistered<WorldTransform>())
            return;
        std::vector<ZoneCrossingRow> rows;
        Query<Read<WorldTransform>> roots(world);
        roots.ForEachChunkIn(partition, [&](auto& chunk) {
            if (chunk.Count() == 0 || !world.HasComponent<ZoneHunt>(chunk.Entity(0)))
                return;
            rows.resize(chunk.Count());
            (void)rules->Classify(world, chunk, rows);
            for (std::uint32_t row = 0; row < chunk.Count(); ++row)
                for (Hunter& hunter : hunters)
                    if (hunter.Entity == chunk.Entity(row))
                        hunter.Lift = rows[row].CapsuleRadius + rows[row].CapsuleHalfHeight;
        });
    }

    // The whole form keeps its place inside its record, under LocalTransform's key.
    const IComponentSerializer* TransformSerializer(const ComponentSerializerRegistry& serializers)
    {
        return serializers.FindByType(ResolveComponentTypeId<LocalTransform>());
    }

    JsonValue* PlaceField(const GainedZoneMember& member, JsonValue& value, const ComponentSerializerRegistry& serializers)
    {
        if (member.Form == kMovedGainedForm)
            return value.Find("place");
        if (member.Form == kSourceGainedForm)
            return value.Find("root");
        const IComponentSerializer* transform = TransformSerializer(serializers);
        return member.Form == kWholeGainedForm && transform != nullptr && value.IsObject() ? value.Find(transform->JsonKey())
                                                                                          : nullptr;
    }

    std::optional<Transform3f> PlaceOf(const GainedZoneMember& member, const ComponentSerializerRegistry& serializers)
    {
        std::optional<ZoneListEntity> saved = DecodeGainedMember(member.Payload);
        const JsonValue* field = saved.has_value() ? PlaceField(member, saved->Value, serializers) : nullptr;
        if (field == nullptr)
            return std::nullopt;
        if (member.Form == kWholeGainedForm)
        {
            LocalTransform local;
            return FromJson(*field, local) ? std::optional(local.Value) : std::nullopt;
        }
        Transform3f place = Transform3f::Identity();
        return FromJson(*field, place) ? std::optional(place) : std::nullopt;
    }

    std::optional<GainedZoneMember> WithPlace(const GainedZoneMember& member, const Transform3f& place,
                                              const ComponentSerializerRegistry& serializers)
    {
        std::optional<ZoneListEntity> saved = DecodeGainedMember(member.Payload);
        JsonValue* field = saved.has_value() ? PlaceField(member, saved->Value, serializers) : nullptr;
        if (field == nullptr)
            return std::nullopt;
        *field = member.Form == kWholeGainedForm ? ToJson(LocalTransform{ place }) : ToJson(place);
        return GainedZoneMember{ member.Form, EncodeGainedMember(*saved) };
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
                if (const std::optional<ZoneListEntity> saved = DecodeGainedMember(member.Member.Payload))
                    if (const JsonValue* parent = saved->Value.Find("parent"); parent != nullptr && parent->IsString())
                        if (const std::optional<PersistentEntityId> id = PersistentEntityIdFromString(parent->AsString()))
                            parented.emplace_back(member.Id, *id);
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

    // The zone the focus's subject is in by the shared zone rule (zone/ZonePlacement.h), else the focus's own.
    ZoneId TargetZone(const RuntimeWorld& runtime, const WorldPartitionRuntime& partition, FocusSourceId target,
                      std::vector<EntityId>& subjects)
    {
        const World& world = runtime.Entities();
        FocusSubjects(world, subjects);
        const auto followed = std::ranges::find_if(
            subjects, [&](EntityId candidate) { return SourceFollowing(world, candidate) == target; });
        const EntityId subject = followed != subjects.end() ? *followed : EntityId{};
        if (subject.IsValid() && world.IsAlive(subject))
        {
            const WorldTransform* at = world.TryGet<WorldTransform>(subject);
            if (const std::optional<StoragePartitionId> zone =
                    ZonePartitionOf(world, subject, at != nullptr ? at->Value.Position : Vec3d::Zero()))
                if (const RuntimeZoneRecord* record = runtime.FindPartition(*zone))
                    return record->Id;
        }
        return partition.FocusZone(target);
    }

    bool IsAlive(const World& world, PersistentEntityId id)
    {
        const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
        return identities != nullptr && world.IsAlive(identities->TryResolve(id));
    }
}

void ZoneLandings::Register(ZoneLandingFn landing)
{
    if (std::ranges::find(Landings, landing) == Landings.end())
        Landings.push_back(landing);
}

std::optional<Vec3d> ZoneLandings::Of(const RuntimeWorld& runtime, const DockEndpoint& dock) const
{
    for (const ZoneLandingFn landing : Landings)
        if (const std::optional<Vec3d> found = landing(runtime, dock))
            return found;
    return std::nullopt;
}

void InstallZoneLanding(World& world, ZoneLandingFn landing)
{
    ZoneLandings& landings =
        world.HasResource<ZoneLandings>() ? world.GetResource<ZoneLandings>() : world.AddResource<ZoneLandings>();
    landings.Register(landing);
}

void ZoneHuntQuarries::Register(ZoneHuntQuarryFn quarry)
{
    if (std::ranges::find(Quarries, quarry) == Quarries.end())
        Quarries.push_back(quarry);
}

EntityId ZoneHuntQuarries::Of(const World& world, EntityId hunter, std::span<const EntityId> subjects) const
{
    for (const ZoneHuntQuarryFn quarry : Quarries)
        if (const EntityId found = quarry(world, hunter, subjects); found.IsValid())
            return found;
    return {};
}

void InstallZoneHuntQuarry(World& world, ZoneHuntQuarryFn quarry)
{
    ZoneHuntQuarries& quarries = world.HasResource<ZoneHuntQuarries>() ? world.GetResource<ZoneHuntQuarries>()
                                                                       : world.AddResource<ZoneHuntQuarries>();
    quarries.Register(quarry);
}

void ZoneHuntTravel::Start(RuntimeWorld& runtime, const WorldPartitionRuntime& partition,
                           std::span<const ZoneResidencyChange> changes, const Logger* log)
{
    World& world = runtime.Entities();
    ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
    if (store == nullptr || !IsSimulationAuthority(world) || !world.IsRegistered<ZoneHunt>())
        return;
    const ZoneHuntQuarries* quarries = world.TryGetResource<ZoneHuntQuarries>();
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
        FindLifts(world, detaching, hunters);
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
            if (!(hunter.Speed > 0.0f))
            {
                refuse("its speed is not positive");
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
            const EntityId quarry = quarries != nullptr ? quarries->Of(world, hunter.Entity, Subjects) : EntityId{};
            const std::optional<FocusSourceId> target = SourceFollowing(world, quarry);
            if (!target.has_value())
                continue;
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
            store->RecordHunt(scope, HuntingZoneEntry{ hunter.Id, {}, 0.0f, hunter.Speed, hunter.Lift, *target }, forgotten);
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
    const ZoneStateLevelId level = runtime.PersistentStateScope().Level;
    if (store == nullptr || serialization == nullptr || serialization->Serializers == nullptr
        || serialization->Context == nullptr || !IsSimulationAuthority(world) || !level.IsValid())
        return;
    const ComponentSerializerRegistry& serializers = *serialization->Serializers;
    const ZoneLandings* landings = world.TryGetResource<ZoneLandings>();
    std::vector<PersistentEntityId> party;

    for (auto [at, hunt] : store->HuntsOf(level))
    {
        if (IsAlive(world, hunt.Id))
        {
            store->ForgetHunt(at, hunt.Id);
            continue;
        }
        // A zone loading or loaded makes the record itself, so it does not leave.
        if (runtime.FindZone(at.Zone) != nullptr)
            continue;
        const GainedEntityState* recorded = store->GainedMemberOf(at, hunt.Id);
        if (recorded == nullptr)
        {
            if (log != nullptr)
                log->Warn("zone hunt: {}'s record is no longer in zone {}, so its hunt ends",
                          PersistentEntityIdToString(hunt.Id), ZoneIdToString(at.Zone));
            store->ForgetHunt(at, hunt.Id);
            continue;
        }
        GainedEntityState member = *recorded;
        double budget = elapsed;
        bool ended = false;
        for (int hop = 0; hop < kMaxHopsPerAdvance; ++hop)
        {
            const std::optional<Transform3f> place = PlaceOf(member.Member, serializers);
            if (!hunt.Next.IsValid())
            {
                const ZoneId goal = TargetZone(runtime, partition, hunt.Target, Subjects);
                const DockEndpoint* dock = goal.IsValid() ? FirstDockToward(partition.Index(), at.Zone, goal) : nullptr;
                if (dock == nullptr || !place.has_value())
                    break;
                hunt.Next = dock->Id;
                hunt.SecondsLeft += Vec3d::Distance(place->Position, dock->Frame.Origin) / hunt.Speed;
            }
            if (hunt.SecondsLeft > budget)
            {
                hunt.SecondsLeft -= static_cast<float>(budget);
                break;
            }
            budget -= hunt.SecondsLeft;
            hunt.SecondsLeft = 0.0f;
            const DockEndpoint* dock = FindDock(partition.Index(), at.Zone, hunt.Next);
            hunt.Next = {};
            if (dock == nullptr)
                continue;
            const RuntimeZoneRecord* reached = runtime.FindZone(dock->OtherZone);
            Transform3f landing = place.value_or(Transform3f::Identity());
            landing.Position = dock->Frame.Origin + dock->Frame.Normal * kLandingStep;
            if (const std::optional<Vec3d> floor =
                    landings != nullptr && reached != nullptr && reached->State == RuntimeZoneLoadState::Resident
                        ? landings->Of(runtime, *dock)
                        : std::nullopt)
                landing.Position = *floor + Vec3d::Up() * hunt.Lift;
            std::optional<GainedZoneMember> arriving = WithPlace(member.Member, landing, serializers);
            const ZoneStateScope next{ at.Level, dock->OtherZone };
            store->ForgetHunt(at, hunt.Id);
            party = PartyOf(*store, at, hunt.Id);
            store->MoveHeld(at, next, HeldByParty(*store, at, party, serializers));
            for (std::size_t part = 1; part < party.size(); ++part)
                if (const GainedEntityState* carried = store->GainedMemberOf(at, party[part]))
                    (void)store->MoveMember(at, next, party[part], carried->Member);
            if (!arriving.has_value() || !store->MoveMember(at, next, hunt.Id, std::move(*arriving)))
            {
                if (log != nullptr)
                    log->Error("zone hunt: {}'s record in zone {} does not say where it stands, so its hunt ends",
                               PersistentEntityIdToString(hunt.Id), ZoneIdToString(at.Zone));
                ended = true;
                break;
            }
            ++Total.Hops;
            at = next;
            member = *store->GainedMemberOf(at, hunt.Id);
            if (const RuntimeZoneRecord* zone = runtime.FindZone(at.Zone))
            {
                if (zone->State == RuntimeZoneLoadState::Resident)
                {
                    ended = true;
                    if (MakeZoneGainedMembers(world, zone->Partition, at, party, serializers, *serialization->Context))
                        ++Total.Arrived;
                    else if (log != nullptr)
                        log->Error("zone hunt: {} reached zone {} and was not made there",
                                   PersistentEntityIdToString(hunt.Id), ZoneIdToString(at.Zone));
                }
                break;
            }
        }
        if (!ended)
            store->RecordHunt(at, hunt, member.Forgotten);
    }
}

ZoneHuntTravel& EnsureZoneHuntTravel(World& world)
{
    return world.HasResource<ZoneHuntTravel>() ? world.GetResource<ZoneHuntTravel>()
                                               : world.AddResource<ZoneHuntTravel>();
}
