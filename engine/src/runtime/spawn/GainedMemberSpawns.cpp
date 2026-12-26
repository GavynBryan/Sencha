#include <runtime/spawn/GainedMemberSpawns.h>

#include <authored/AuthoredEventDispatcher.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <net/NetSpawnPrefab.h>
#include <runtime/spawn/SceneSpawnEvents.h>
#include <world/RuntimeWorld.h>
#include <world/held/HeldRecords.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <zone/KeptWithZone.h>
#include <zone/ZoneCaptureImage.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <algorithm>
#include <utility>

GainedMemberSpawns::GainedMemberSpawns(RuntimeWorld& world, SceneSpawnService& spawns, LoggingProvider& logging,
                                       AuthoredEventDispatcher* events)
    : WorldState(world)
    , Spawns(spawns)
    , Logging(logging)
    , Events(events)
{
}

void GainedMemberSpawns::WithdrawIfForgotten(const GainedSpawnRequests& requests)
{
    if (std::exchange(TimesForgotten, requests.TimesCleared()) == requests.TimesCleared())
        return;
    for (const Spawning& spawning : InFlight)
        (void)Spawns.RequestDespawn(spawning.Spawn);
    InFlight.clear();
}

void GainedMemberSpawns::WithdrawIfUnasked(const GainedSpawnRequests* requests)
{
    const auto asked = [&](const GainedSpawnRequest& inFlight) {
        return requests != nullptr && std::ranges::any_of(requests->Entries(), [&](const GainedSpawnRequest& request) {
                   return request.Scope == inFlight.Scope && request.Id == inFlight.Id
                       && request.Partition == inFlight.Partition;
               });
    };
    const auto kept = std::ranges::stable_partition(
        InFlight, [&](const Spawning& spawning) { return asked(spawning.Asked); }).begin();
    const std::vector<Spawning> withdrawn(kept, InFlight.end());
    InFlight.erase(kept, InFlight.end());
    for (const Spawning& spawning : withdrawn)
    {
        (void)Spawns.RequestDespawn(spawning.Spawn);
        AnnounceWithdrawn(spawning.Asked);
    }
}

void GainedMemberSpawns::Request()
{
    World& world = WorldState.Entities();
    GainedSpawnRequests* requests = world.TryGetResource<GainedSpawnRequests>();
    if (requests != nullptr)
        WithdrawIfForgotten(*requests);
    WithdrawIfUnasked(requests);
    if (requests == nullptr || requests->Entries().empty())
        return;

    const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
    const std::vector<GainedSpawnRequest> waiting(requests->Entries().begin(), requests->Entries().end());
    for (const GainedSpawnRequest& request : waiting)
    {
        if (std::ranges::any_of(InFlight, [&](const Spawning& spawning) {
                return spawning.Asked.Scope == request.Scope && spawning.Asked.Id == request.Id;
            }))
            continue;
        if (request.Partition != PersistentStoragePartition)
        {
            const RuntimeZoneRecord* zone = WorldState.FindZone(request.Scope.Zone);
            if (zone == nullptr || zone->Partition != request.Partition || zone->StateScope != request.Scope)
            {
                requests->Remove(request.Scope, request.Id);
                AnnounceWithdrawn(request);
                continue;
            }
            if (zone->State != RuntimeZoneLoadState::Resident)
                continue;
        }
        if (identities != nullptr && world.IsAlive(identities->TryResolve(request.Id)))
        {
            Logging.GetLogger<GainedMemberSpawns>().Warn(
                "zone state: what the zone gained, {}, is not made; a live entity already has its id",
                PersistentEntityIdToString(request.Id));
            requests->Remove(request.Scope, request.Id);
            continue;
        }
        InFlight.push_back({ .Asked = request,
                             .Spawn = Spawns.RequestSpawn(request.Source, request.Root, request.Partition,
                                                          SceneSpawnLifetime::Independent,
                                                          SceneSpawnOverlay{ request.Patch, request.Id }) });
    }
}

void GainedMemberSpawns::NoteEnded(GainedSpawnRequests& requests)
{
    World& world = WorldState.Entities();
    for (auto& [asked, spawn] : InFlight)
    {
        if (asked.Ended || Spawns.Status(spawn) == SceneSpawnStatus::Pending)
            continue;
        asked.Ended = true;
        requests.MarkEnded(asked.Scope, asked.Id);
        const EntityId root = Spawns.Root(spawn);
        if (!world.IsAlive(root))
            continue;
        if (asked.Replicated)
            ReplicateSpawnedPrefab(world, root, asked.Source);
        RequestTransformHistorySnap(world, root);
    }
}

void GainedMemberSpawns::Settle()
{
    World& world = WorldState.Entities();
    GainedSpawnRequests* requests = world.TryGetResource<GainedSpawnRequests>();
    if (requests == nullptr)
        return;
    NoteEnded(*requests);
    const std::vector<Spawning> settling = InFlight;
    for (const auto& [asked, spawn] : settling)
    {
        if (!asked.Ended || AskersZoneSleeps(asked))
            continue;
        const SceneSpawnStatus status = Spawns.Status(spawn);
        std::erase_if(InFlight, [&](const Spawning& entry) { return entry.Spawn == spawn; });
        requests->Remove(asked.Scope, asked.Id);
        const EntityId root = status == SceneSpawnStatus::Live ? Spawns.Root(spawn) : EntityId{};
        if (!root.IsValid() || !KeepWithZone(world, root))
        {
            if (status == SceneSpawnStatus::Live)
                (void)Spawns.RequestDespawn(spawn);
            Forget(asked, status == SceneSpawnStatus::Live ? "was published without a single root it could keep"
                                                           : "did not spawn from its source");
            AnnounceEnd(asked, EntityId{});
            continue;
        }
        Keep(asked, root);
        AnnounceEnd(asked, root);
    }
}

void GainedMemberSpawns::Keep(const GainedSpawnRequest& asked, EntityId root)
{
    World& world = WorldState.Entities();
    // The spawn placed a new one, and no capture has written it.
    if (asked.New)
        return;
    if (LocalTransform* placed = world.TryGet<LocalTransform>(root))
        placed->Value = asked.Root;
    if (WorldTransform* placed = world.TryGet<WorldTransform>(root))
        placed->Value = asked.Root;
    const ZoneStateSerialization* serialization = world.TryGetResource<ZoneStateSerialization>();
    if (ZoneStateStore* store = world.TryGetResource<ZoneStateStore>(); store != nullptr && KeepsLevelState(world))
        store->RecordGainedImage(asked.Scope, asked.Id,
                                 ZoneCaptureImager(world, *serialization->Serializers).Gained(root));
}

bool GainedMemberSpawns::AskersZoneSleeps(const GainedSpawnRequest& asked) const
{
    const World& world = WorldState.Entities();
    const EntityId at = ResolvePersistableRef(world, asked.AskedAtEntity);
    if (!asked.New || !world.IsAlive(at))
        return false;
    const RuntimeZoneRecord* zone = WorldState.FindPartition(world.GetEntityPartition(at));
    return zone != nullptr && !zone->Participation.Logic;
}

void GainedMemberSpawns::AnnounceEnd(const GainedSpawnRequest& asked, EntityId root)
{
    const World& world = WorldState.Entities();
    const EntityId at = ResolvePersistableRef(world, asked.AskedAtEntity);
    if (!asked.New || Events == nullptr || !world.IsAlive(at))
        return;
    if (root.IsValid())
        (void)Events->Announce(at, SceneSpawned{ .Root = root });
    else
        (void)Events->Announce(at, SceneSpawnFailed{});
}

void GainedMemberSpawns::AnnounceWithdrawn(const GainedSpawnRequest& asked)
{
    const ZoneStateStore* store = WorldState.Entities().TryGetResource<ZoneStateStore>();
    if (store == nullptr || store->GainedMemberOf(asked.Scope, asked.Id) == nullptr)
        AnnounceEnd(asked, EntityId{});
}

void GainedMemberSpawns::Forget(const GainedSpawnRequest& asked, const char* why)
{
    World& world = WorldState.Entities();
    Logger& log = Logging.GetLogger<GainedMemberSpawns>();
    const std::string named = PersistentEntityIdToString(asked.Id);
    log.Error("zone state: what the zone gained, {}, {}; it is dropped, and the spawn service logged why", named, why);
    if (ZoneStateStore* store = world.TryGetResource<ZoneStateStore>())
        store->ForgetGained(asked.Scope, asked.Id);
    if (const std::size_t dropped = DropRecordsAwaiting(world, asked.Id); dropped > 0)
        log.Error("zone state: {} held records waiting for {}, which did not arrive, are dropped", dropped, named);
}
