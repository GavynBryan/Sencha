#include <zone/ZoneStateMemory.h>

#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/Serialize.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/MathSchemas.h>
#include <net/NetReplicationComponents.h>
#include <physics/SensorOverlaps.h>
#include <runtime/spawn/SceneSpawnOverlay.h>
#include <world/SimulationAuthority.h>
#include <world/identity/PersistableRef.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/scene/SceneInstance.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/EntityPatch.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <zone/GainedSpawnRequests.h>
#include <zone/KeptWithZone.h>
#include <zone/WorldPartitionIds.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace
{
    struct ZoneStateCapture
    {
    };

    void RecordPatches(World& world, ZoneStateStore& store, const ZoneStateSerialization& serialization,
                       ZoneCaptureImager& imager, ZoneStateScope scope,
                       std::span<const std::pair<EntityId, PersistentEntityId>> alive)
    {
        Logger& log = serialization.Context->Logging->GetLogger<ZoneStateCapture>();
        std::vector<std::string> failed;
        std::vector<ComponentTypeId> unchanged;
        for (const auto& [entity, id] : alive)
        {
            const ResidentEntityState resident = store.ResidentOf(scope, id);
            if (resident.Baseline == nullptr || imager.Unchanged(entity, *resident.Image))
                continue;
            unchanged.clear();
            imager.UnchangedRows(entity, *resident.Image, unchanged);
            failed.clear();
            const JsonValue* kept = store.PatchOf(scope, id);
            JsonValue patch = CaptureEntityPatch(world, entity, *resident.Baseline, ComponentPersistenceSet{ .Saved = true },
                                                 *serialization.Serializers, *serialization.Context, kept, &failed,
                                                 unchanged);
            for (const std::string& key : failed)
                log.Error("zone state: {}'s '{}' could not be written; what was kept of it stays",
                          PersistentEntityIdToString(id), key);
            if (!failed.empty() && kept != nullptr)
                for (const std::string& key : failed)
                    if (const JsonValue* member = kept->Find(key))
                        patch.AsObject().emplace_back(key, *member);
            store.RecordPatch(scope, id, std::move(patch));
            *resident.Image = failed.empty() ? imager.Authored(entity, *resident.Baseline) : ZoneCaptureImage{};
        }
    }

    void RecordOccupancy(World& world, ZoneStateStore& store, ZoneStateScope scope,
                         std::span<const std::pair<EntityId, PersistentEntityId>> alive, ZoneCapture capture)
    {
        SensorOverlaps* overlaps = world.TryGetResource<SensorOverlaps>();
        std::vector<SensorSeed> pairs;
        if (overlaps != nullptr && (!overlaps->Heard().empty() || !overlaps->Seeds().empty() || !overlaps->Awaited().empty()))
        {
            std::vector<std::pair<EntityId, PersistentEntityId>> sensors(alive.begin(), alive.end());
            std::ranges::sort(sensors, {}, &std::pair<EntityId, PersistentEntityId>::first);
            const auto sensorId = [&](EntityId sensor) {
                const auto found = std::ranges::lower_bound(sensors, sensor, {}, &std::pair<EntityId, PersistentEntityId>::first);
                return found != sensors.end() && found->first == sensor ? found->second : PersistentEntityId{};
            };
            const auto take = [&](SensorPair pair) {
                const SensorSeed seed{ sensorId(pair.Sensor), PersistableRefOf(world, pair.Activator).Target };
                if (seed.Sensor.IsValid())
                    pairs.push_back(seed);
            };
            std::ranges::for_each(overlaps->Heard(), take);
            std::ranges::for_each(overlaps->Seeds(), take);
            const auto awaitedHere = [&](const SensorSeed& seed) {
                return std::ranges::any_of(sensors, [&](const auto& sensor) { return sensor.second == seed.Sensor; });
            };
            std::ranges::copy_if(overlaps->Awaited(), std::back_inserter(pairs), awaitedHere);
            if (capture == ZoneCapture::Detach)
                overlaps->ForgetAwaitedIf(awaitedHere);
        }
        store.RecordOccupied(scope, std::move(pairs));
    }

    struct SourceCache
    {
        const ZoneStateSerialization& Serialization;
        std::vector<std::pair<AssetId, std::optional<EntityBuildPackage>>> Built;

        const EntityBuildPackage* Of(AssetId source)
        {
            if (!Serialization.SourcePackage || !source.IsValid())
                return nullptr;
            auto found = std::ranges::find(Built, source, &std::pair<AssetId, std::optional<EntityBuildPackage>>::first);
            if (found == Built.end())
                found = Built.insert(Built.end(), { source, Serialization.SourcePackage(source) });
            return found->second.has_value() ? &*found->second : nullptr;
        }
    };

    const SceneInstance* SpawnedRootOf(const World& world, EntityId entity)
    {
        if (!world.IsRegistered<SceneInstance>() || (world.IsRegistered<Parent>() && world.HasComponent<Parent>(entity)))
            return nullptr;
        return world.TryGet<SceneInstance>(entity);
    }

    // A kept entity with a parent that has an id is written `moved` without an origin, so its parent is kept.
    bool KeptChildOf(const World& world, EntityId entity)
    {
        const Parent* parent = world.IsRegistered<Parent>() ? world.TryGet<Parent>(entity) : nullptr;
        const PersistentIdComponent* parentId =
            parent != nullptr && world.IsAlive(parent->Entity) ? world.TryGet<PersistentIdComponent>(parent->Entity) : nullptr;
        return parentId != nullptr && parentId->Id.IsValid();
    }

    GainedZoneMember FromSource(const World& world, EntityId entity, PersistentEntityId id, AssetId source,
                                const EntityBuildPackage& prefab, const ZoneStateSerialization& serialization)
    {
        const SceneSpawnOverlay overlay =
            CaptureSpawnOverlay(world, entity, prefab, *serialization.Serializers, *serialization.Context);
        const LocalTransform* placed = world.TryGet<LocalTransform>(entity);
        return EncodeSourceGainedMember({ .Id = id,
                                          .Source = source,
                                          .Root = placed != nullptr ? placed->Value : Transform3f::Identity(),
                                          .Patch = overlay.RootPatch,
                                          .Replicated = IsReplicated(world, entity) });
    }

    // Its place is its LocalTransform, in its parent's frame, kept beside the record rather than in it.
    GainedZoneMember Moved(const World& world, EntityId entity, PersistentEntityId id, std::optional<ZoneId> origin,
                           const ZoneStateSerialization& serialization, std::vector<std::string>& failed)
    {
        JsonValue record = WriteEntityRecord(world, entity, *serialization.Serializers, *serialization.Context,
                                             { .Declared = { .Authored = true, .Saved = true } },
                                             SceneRecordPurpose::Save, &failed);
        if (const IComponentSerializer* transform =
                serialization.Serializers->FindByType(ResolveComponentTypeId<LocalTransform>());
            transform != nullptr && record.IsObject())
            std::erase_if(record.AsObject(), [&](const auto& member) { return member.first == transform->JsonKey(); });
        const LocalTransform* placed = world.TryGet<LocalTransform>(entity);
        const Parent* parent = world.IsRegistered<Parent>() ? world.TryGet<Parent>(entity) : nullptr;
        const PersistentIdComponent* parentId = parent != nullptr && world.IsAlive(parent->Entity)
            ? world.TryGet<PersistentIdComponent>(parent->Entity)
            : nullptr;
        MovedGainedMember member;
        member.Id = id;
        member.Origin = origin;
        if (parentId != nullptr && parentId->Id.IsValid())
            member.Parent = parentId->Id;
        member.Place = placed != nullptr ? placed->Value : Transform3f::Identity();
        member.Record = std::move(record);
        member.Replicated = IsReplicated(world, entity);
        return EncodeMovedGainedMember(member);
    }

    // One the zone was asked for since it was read, which no capture has written.
    GainedEntityState AskedFor(const GainedSpawnRequest& request)
    {
        return { request.Id, ZoneStateForgetting::Never,
                 EncodeSourceGainedMember({ .Id = request.Id, .Source = request.Source, .Root = request.Root,
                                            .Patch = request.Patch, .New = request.New,
                                            .AskedAtEntity = request.AskedAtEntity.Target,
                                            .Replicated = request.Replicated }) };
    }

    void RecordGained(const World& world, ZoneStateStore& store, const ZoneStateSerialization& serialization,
                      ZoneCaptureImager& imager, ZoneStateScope scope,
                      std::span<const std::pair<EntityId, PersistentEntityId>> alive)
    {
        std::vector<GainedEntityState> gained;
        std::vector<std::pair<PersistentEntityId, ZoneCaptureImage>> images;
        if (const GainedSpawnRequests* spawning = world.TryGetResource<GainedSpawnRequests>())
            for (const GainedSpawnRequest& request : spawning->Entries())
            {
                if (request.Scope != scope)
                    continue;
                const GainedEntityState* read = store.GainedMemberOf(scope, request.Id);
                gained.push_back(read != nullptr ? *read : AskedFor(request));
            }
        Logger& log = serialization.Context->Logging->GetLogger<ZoneStateCapture>();
        std::vector<std::string> failed;
        for (const auto& [entity, id] : alive)
        {
            const std::optional<MovedMemberState> moved = store.MovedMemberOf(scope, id);
            if (!moved.has_value() || moved->Forgotten == ZoneStateForgetting::AtDetach)
                continue;
            if (ZoneCaptureImage* image = store.GainedImageOf(scope, id); image != nullptr && imager.Unchanged(entity, *image))
                if (const GainedEntityState* previous = store.GainedMemberOf(scope, id);
                    previous != nullptr && previous->Forgotten == moved->Forgotten)
                {
                    gained.push_back(*previous);
                    continue;
                }
            failed.clear();
            gained.push_back(GainedEntityState{ id, moved->Forgotten,
                                                Moved(world, entity, id, moved->Origin, serialization, failed) });
            for (const std::string& key : failed)
                log.Error("zone state: {}, which another zone authored, left out its '{}', which could not be written",
                          PersistentEntityIdToString(id), key);
            images.emplace_back(id, failed.empty() ? imager.Gained(entity) : ZoneCaptureImage{});
        }
        if (world.IsRegistered<KeptWithZone>())
        {
            const ComponentId kept = world.GetComponentId<KeptWithZone>();
            SourceCache sources{ serialization, {} };
            for (const auto& [entity, id] : alive)
            {
                if (!world.HasComponent(entity, kept))
                    continue;
                const ZoneStateForgetting forgotten = ForgettingOfKept(world, entity);
                if (forgotten == ZoneStateForgetting::AtDetach)
                    continue;
                if (ZoneCaptureImage* image = store.GainedImageOf(scope, id);
                    image != nullptr && imager.Unchanged(entity, *image))
                    if (const GainedEntityState* previous = store.GainedMemberOf(scope, id);
                        previous != nullptr && previous->Forgotten == forgotten)
                    {
                        gained.push_back(*previous);
                        continue;
                    }
                if (KeptChildOf(world, entity))
                {
                    failed.clear();
                    gained.push_back(GainedEntityState{
                        id, forgotten, Moved(world, entity, id, std::nullopt, serialization, failed) });
                    for (const std::string& key : failed)
                        log.Error("zone state: what the zone gained, {}, left out its '{}', which could not be written",
                                  PersistentEntityIdToString(id), key);
                    images.emplace_back(id, failed.empty() ? imager.Gained(entity) : ZoneCaptureImage{});
                    continue;
                }
                if (const SceneInstance* instance = SpawnedRootOf(world, entity))
                {
                    if (const EntityBuildPackage* prefab = sources.Of(instance->Source))
                    {
                        gained.push_back(GainedEntityState{
                            id, forgotten, FromSource(world, entity, id, instance->Source, *prefab, serialization) });
                        images.emplace_back(id, imager.Gained(entity));
                        continue;
                    }
                    log.Error("zone state: what the zone gained, {}, is written whole: its source {} no longer resolves,"
                              " and a whole record does not hold its children",
                              PersistentEntityIdToString(id), AssetIdToString(instance->Source));
                }
                failed.clear();
                JsonValue record = WriteEntityRecord(world, entity, *serialization.Serializers, *serialization.Context,
                                                     { .Declared = { .Authored = true, .Saved = true } },
                                                     SceneRecordPurpose::Save, &failed);
                for (const std::string& key : failed)
                    log.Error("zone state: what the zone gained, {}, left out its '{}', which could not be written",
                              PersistentEntityIdToString(id), key);
                gained.push_back(GainedEntityState{
                    id, forgotten,
                    GainedZoneMember{ std::string(kWholeGainedForm),
                                      EncodeGainedMember(ZoneListEntity{ id, std::move(record) }) } });
                images.emplace_back(id, failed.empty() ? imager.Gained(entity) : ZoneCaptureImage{});
            }
        }
        store.RecordGained(scope, std::move(gained));
        for (auto& [id, image] : images)
            store.RecordGainedImage(scope, id, std::move(image));
    }
}

bool KeepsLevelState(const World& world)
{
    const ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
    const ZoneStateSerialization* serialization = world.TryGetResource<ZoneStateSerialization>();
    return store != nullptr && store->KeepsLevelState() && serialization != nullptr && serialization->Serializers != nullptr;
}

std::vector<EntityId> IdentifiedEntitiesIn(World& world, StoragePartitionId partition)
{
    std::vector<EntityId> identified;
    if (!world.IsRegistered<PersistentIdComponent>())
        return identified;
    StoragePartitionSet partitions;
    partitions.Add(partition);
    Query<Read<PersistentIdComponent>> query(world);
    query.ForEachChunkIn(partitions, [&](auto& view) {
        const auto ids = view.template Read<PersistentIdComponent>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (ids[row].Id.IsValid())
                identified.push_back(view.Entity(row));
    });
    return identified;
}

void CaptureZoneState(World& world, ZoneStateScope scope, std::span<const EntityId> identified, ZoneCapture capture)
{
    ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
    if (store == nullptr || !scope.IsValid() || !world.IsRegistered<PersistentIdComponent>()
        || !IsSimulationAuthority(world))
        return;

    std::vector<std::pair<EntityId, PersistentEntityId>> alive;
    std::vector<PersistentEntityId> live;
    alive.reserve(identified.size());
    live.reserve(identified.size());
    for (const EntityId entity : identified)
        if (const PersistentIdComponent* id = world.IsAlive(entity) ? world.TryGet<PersistentIdComponent>(entity) : nullptr;
            id != nullptr && id->Id.IsValid())
        {
            alive.emplace_back(entity, id->Id);
            live.push_back(id->Id);
        }

    if (const ZoneStateSerialization* serialization = world.TryGetResource<ZoneStateSerialization>();
        KeepsLevelState(world) && serialization->Context != nullptr)
    {
        ZoneCaptureImager imager(world, *serialization->Serializers);
        RecordPatches(world, *store, *serialization, imager, scope, alive);
        RecordGained(world, *store, *serialization, imager, scope, alive);
        RecordOccupancy(world, *store, scope, alive, capture);
    }
    store->RecordCapture(scope, live, capture);
    if (GainedSpawnRequests* spawning = world.TryGetResource<GainedSpawnRequests>();
        spawning != nullptr && capture == ZoneCapture::Detach)
        spawning->ForgetZone(scope);
}

ZoneAccountIds AccountIdsOf(World& world, ZoneStateScope scope, StoragePartitionId partition)
{
    ZoneAccountIds ids;
    const ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
    if (store == nullptr)
        return ids;
    std::vector<PersistentEntityId> live;
    for (const EntityId entity : IdentifiedEntitiesIn(world, partition))
        live.push_back(world.TryGet<PersistentIdComponent>(entity)->Id);
    // Level content the scope did not author was carried in, whether or not a move recorded it. A prefab's
    // own ids are not level content: a client builds the prefab itself.
    for (const PersistentEntityId id : live)
        if (IsAuthoredPersistentEntityId(id) && !store->IsAuthoredBy(scope, id) && store->IsZoneAuthored(id))
            ids.Moved.push_back(id);
    std::ranges::sort(ids.Moved, {}, &PersistentEntityId::Value);
    if (scope.IsValid())
        ids.Absent = store->AbsentAuthored(scope, live);
    return ids;
}

void SeedOccupantsThatLeft(World& world)
{
    SensorOverlaps* overlaps = world.TryGetResource<SensorOverlaps>();
    const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
    if (overlaps == nullptr || overlaps->Awaited().empty() || identities == nullptr)
        return;
    if (const GainedSpawnRequests* spawning = world.TryGetResource<GainedSpawnRequests>();
        spawning != nullptr && !std::ranges::all_of(spawning->Entries(), &GainedSpawnRequest::Ended))
        return;
    overlaps->ForgetAwaitedIf([&](const SensorSeed& seed) {
        const EntityId sensor = identities->TryResolve(seed.Sensor);
        if (!world.IsAlive(sensor) || world.IsAlive(identities->TryResolve(seed.Occupant)))
            return false;
        overlaps->Seed(SensorPair{ sensor, EntityId{} });
        return true;
    });
}

ZoneAccount AccountZone(World& world, ZoneStateScope scope, StoragePartitionId partition)
{
    ZoneAccountIds ids = AccountIdsOf(world, scope, partition);
    ZoneAccount account;
    account.Absent = std::move(ids.Absent);
    account.Moved = MovedMemberPayloads(world, scope, ids.Moved);
    return account;
}

std::vector<std::vector<std::byte>> MovedMemberPayloads(const World& world, ZoneStateScope scope,
                                                        std::span<const PersistentEntityId> members)
{
    std::vector<std::vector<std::byte>> payloads;
    const ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
    const ZoneStateSerialization* serialization = world.TryGetResource<ZoneStateSerialization>();
    const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
    if (store == nullptr || identities == nullptr || serialization == nullptr || serialization->Serializers == nullptr
        || serialization->Context == nullptr)
        return payloads;
    std::vector<std::string> failed;
    for (const PersistentEntityId id : members)
    {
        const EntityId entity = identities->TryResolve(id);
        if (!world.IsAlive(entity))
            continue;
        const std::optional<MovedMemberState> moved = store->MovedMemberOf(scope, id);
        payloads.push_back(Moved(world, entity, id, moved.has_value() ? std::optional(moved->Origin) : std::nullopt,
                                 *serialization, failed)
                               .Payload);
    }
    for (const std::string& key : failed)
        serialization->Context->Logging->GetLogger<ZoneStateCapture>().Error(
            "zone state: a member another zone authored is sent without its '{}', which could not be written", key);
    return payloads;
}
