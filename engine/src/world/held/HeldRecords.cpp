#include <world/held/HeldRecords.h>

#include <ecs/PartitionFollowers.h>
#include <ecs/World.h>
#include <net/NetReplicationComponents.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/held/Held.h>
#include <world/held/HeldRecordForms.h>
#include <world/held/HeldRecordIndex.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentIdMint.h>
#include <world/scene/SceneInstance.h>
#include <zone/KeptWithZone.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <cassert>
#include <vector>

namespace
{

    void AnchorTo(World& world, EntityId record, std::optional<EntityId> anchor)
    {
        if (!world.IsRegistered<NetRelevanceAnchor>())
            return;
        NetRelevanceAnchor* current = world.TryGet<NetRelevanceAnchor>(record);
        if (!anchor.has_value())
        {
            if (current != nullptr)
                world.RemoveComponent<NetRelevanceAnchor>(record);
            return;
        }
        if (current == nullptr)
            world.AddComponent<NetRelevanceAnchor>(record, NetRelevanceAnchor{ .Anchor = *anchor });
        else
            current->Anchor = *anchor;
    }

    [[nodiscard]] bool KeepsAuthoredId(const World& world, EntityId record, EntityId holder)
    {
        return KeepsLevelState(world) && holder.IsValid() && HasAuthoredPersistentId(world, holder)
            && world.GetEntityPartition(holder) == world.GetEntityPartition(record);
    }

    enum class Leaving : std::uint8_t
    {
        Group,
        Identity,
        GroupAndIdentity,
    };

    void LeaveAuthoredSelf(World& world, const HeldRecordIndex& index, EntityId record, Leaving leaving, int depth)
    {
        if (depth >= kHeldDeepestNesting)
            return;
        if (leaving != Leaving::Identity && world.IsRegistered<SceneInstance>() && world.HasComponent<SceneInstance>(record))
            world.RemoveComponent<SceneInstance>(record);
        PersistentEntityId identity;
        if (leaving != Leaving::Group && HasAuthoredPersistentId(world, record))
        {
            identity = MintRuntimePersistentId(world);
            if (identity.IsValid())
                (void)world.ReplaceComponent<PersistentIdComponent>(record, PersistentIdComponent{ identity });
        }
        const std::span<const EntityId> listed = index.RecordsOf(record);
        const std::vector<EntityId> held(listed.begin(), listed.end());
        for (const EntityId inner : held)
        {
            if (identity.IsValid())
                NameHeldHolder(world, inner);
            LeaveAuthoredSelf(world, index, inner, leaving, depth + 1);
        }
    }

    // An authored record leaves its zone only by leaving its authored identity
    // first, so an authored record is always in its authoring zone's partition.
    void FollowHolders(void*, World& world, std::span<const EntityPartitionMove> moves)
    {
        const HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>();
        if (index == nullptr)
            return;
        const bool authority = IsSimulationAuthority(world);
        std::vector<EntityId> records;
        for (const EntityPartitionMove& move : moves)
        {
            const std::span<const EntityId> held = index->RecordsOf(move.Entity);
            records.assign(held.begin(), held.end());
            for (const EntityId record : records)
            {
                if (!world.IsAlive(record) || world.GetEntityPartition(record) == move.Current)
                    continue;
                if (authority && HasAuthoredPersistentId(world, record))
                    LeaveAuthoredSelf(world, *index, record, Leaving::GroupAndIdentity, 0);
                (void)world.MoveEntityToPartition(record, move.Current);
            }
        }
    }

    StoragePartitionId SettledPartition(const World& world, EntityId holder)
    {
        return holder.IsValid() ? world.GetEntityPartition(holder) : PersistentStoragePartition;
    }

    void Settle(World& world, const HeldRecordIndex& index, EntityId record)
    {
        if (!world.IsAlive(record) || !index.Lists(record))
            return;
        const EntityId holder = index.HolderOf(record);
        if (holder.IsValid() && !world.IsAlive(holder))
        {
            world.DestroyEntity(record);
            return;
        }
        (void)EnsurePersistentId(world, record);
        MarkReplicated(world, record);
        if (index.AwaitedHolderOf(record).IsValid())
        {
            AnchorTo(world, record, EntityId{});
            return;
        }
        if (holder.IsValid())
        {
            NameHeldHolder(world, record);
            AnchorTo(world, record, holder);
        }
        else
            AnchorTo(world, record, std::nullopt);
        if (const StoragePartitionId partition = SettledPartition(world, holder);
            world.GetEntityPartition(record) != partition)
            (void)world.MoveEntityToPartition(record, partition);
    }

    std::uint16_t PositionAfterLast(World& world, HeldRecordIndex& index, EntityId holder)
    {
        if (index.Renumber(holder))
            for (const EntityId listed : index.RecordsOf(holder))
                world.TryGet<Held>(listed)->Position = index.PositionOf(listed);
        return index.NextPosition(holder);
    }
}

HeldRecordIndex& InstallHeldRecords(World& world)
{
    HeldRecordIndex& index = world.HasResource<HeldRecordIndex>() ? world.GetResource<HeldRecordIndex>()
                                                                  : world.AddResource<HeldRecordIndex>();
    if (!index.Follower.IsValid())
    {
        PartitionFollowers& followers = world.HasResource<PartitionFollowers>() ? world.GetResource<PartitionFollowers>()
                                                                                : world.AddResource<PartitionFollowers>();
        index.Follower = followers.Register(nullptr, &FollowHolders);
    }
    return index;
}

void HoldRecord(World& world, EntityId record, EntityId holder, std::optional<std::uint16_t> position)
{
    if (!IsSimulationAuthority(world) || !world.IsAlive(record) || (holder.IsValid() && !world.IsAlive(holder)))
        return;
    HeldRecordIndex& index = InstallHeldRecords(world);
    if (index.Lists(record) && (index.HolderOf(record) != holder || index.AwaitedHolderOf(record).IsValid()))
        LeaveAuthoredSelf(world, index, record,
                          KeepsAuthoredId(world, record, holder) ? Leaving::Group : Leaving::GroupAndIdentity, 0);
    const Held held{ .Holder = MakePersistableRef(world, holder),
                     .Position = position.has_value() ? *position : PositionAfterLast(world, index, holder) };
    if (world.HasComponent<Held>(record))
        (void)world.ReplaceComponent<Held>(record, held);
    else
        world.AddComponent<Held>(record, held);
    Settle(world, index, record);
}

EntityId PlaceHeldRecord(World& world, EntityId holder, ArchetypeSignature values, std::optional<std::uint16_t> position)
{
    if (!IsSimulationAuthority(world) || !world.IsRegistered<Held>() || (holder.IsValid() && !world.IsAlive(holder)))
        return {};
    HeldRecordIndex& index = InstallHeldRecords(world);
    const Held held{ .Holder = MakePersistableRef(world, holder),
                     .Position = position.has_value() ? *position : PositionAfterLast(world, index, holder) };
    const PersistentEntityId identity =
        world.IsRegistered<PersistentIdComponent>() ? MintRuntimePersistentId(world) : PersistentEntityId{};
    const bool replicated = world.IsRegistered<NetReplicated>();
    const bool anchored = holder.IsValid() && world.IsRegistered<NetRelevanceAnchor>();
    values.set(world.GetComponentId<Held>());
    if (identity.IsValid())
        values.set(world.GetComponentId<PersistentIdComponent>());
    if (replicated)
        values.set(world.GetComponentId<NetReplicated>());
    if (anchored)
        values.set(world.GetComponentId<NetRelevanceAnchor>());

    const EntityId record = world.CreateEntityWithSignature(SettledPartition(world, holder), values);
    if (identity.IsValid())
        (void)world.InitializeComponent<PersistentIdComponent>(record, PersistentIdComponent{ identity });
    if (replicated)
        (void)world.InitializeComponent<NetReplicated>(record);
    if (anchored)
        (void)world.InitializeComponent<NetRelevanceAnchor>(record, NetRelevanceAnchor{ .Anchor = holder });
    (void)world.InitializeComponent<Held>(record, held);
    return record;
}

void NameHeldHolder(World& world, EntityId record)
{
    const HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>();
    const EntityId holder = index != nullptr ? index->HolderOf(record) : EntityId{};
    if (!holder.IsValid())
        return;
    const PersistableRef named = MakePersistableRef(world, holder);
    if (Held* held = world.TryGet<Held>(record); held != nullptr && held->Holder != named)
        held->Holder = named;
}

void NoteHeldRecordChanged(World& world, EntityId record)
{
    HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>();
    if (index == nullptr)
        return;
    if (IsSimulationAuthority(world) && world.IsAlive(record) && HasAuthoredPersistentId(world, record)
        && !KeepsAuthoredId(world, record, index->HolderOf(record)))
        LeaveAuthoredSelf(world, *index, record, Leaving::Identity, 0);
    index->NoteChanged(record);
}

void SettleHeldRecords(World& world)
{
    HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>();
    if (index == nullptr)
        return;
    const bool authority = IsSimulationAuthority(world);
    std::vector<EntityId> records;
    for (;;)
    {
        const std::vector<EntityId> departed = index->TakeDeparted();
        const std::vector<EntityId> unsettled = index->TakeUnsettled();
        if (departed.empty() && unsettled.empty())
            return;
        for (const EntityId holder : departed)
        {
            if (world.IsAlive(holder) || !authority)
                continue;
            const std::span<const EntityId> held = index->RecordsOf(holder);
            records.assign(held.begin(), held.end());
            for (const EntityId record : records)
                if (world.IsAlive(record))
                    world.DestroyEntity(record);
        }
        if (authority)
            for (const EntityId record : unsettled)
                Settle(world, *index, record);
    }
}

HeldRecordKeeping KeepingOfHeld(const World& world, const ZoneStateStore& store, ZoneStateScope scope, EntityId holder)
{
    const PersistentIdComponent* identity = world.IsAlive(holder) ? world.TryGet<PersistentIdComponent>(holder) : nullptr;
    if (identity == nullptr || !identity->Id.IsValid())
        return HeldRecordKeeping::None;
    const bool authored = IsAuthoredPersistentEntityId(identity->Id);
    if (!authored && !(KeepsLevelState(world) && IsKeptWithZone(world, holder)))
        return HeldRecordKeeping::None;
    switch (authored ? store.ForgettingOf(scope, identity->Id) : ForgettingOfKept(world, holder))
    {
    case ZoneStateForgetting::Never:
        return HeldRecordKeeping::Durable;
    case ZoneStateForgetting::AtRestore:
        return HeldRecordKeeping::Session;
    case ZoneStateForgetting::AtDetach:
        break;
    }
    return HeldRecordKeeping::None;
}

void ParkHeldRecords(World& world, ZoneStateScope scope, std::span<const EntityId> holders)
{
    HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>();
    ZoneStateStore* memory = world.TryGetResource<ZoneStateStore>();
    if (index == nullptr || memory == nullptr || !scope.IsValid() || !IsSimulationAuthority(world))
        return;
    std::vector<EntityId> durable;
    std::vector<EntityId> session;
    std::vector<EntityId> records;
    for (const EntityId holder : holders)
    {
        const PersistentIdComponent* identity =
            world.IsAlive(holder) ? world.TryGet<PersistentIdComponent>(holder) : nullptr;
        if (identity == nullptr)
            continue;
        if (const PersistentEntityId awaited = index->AwaitedHolderOf(holder); awaited.IsValid())
        {
            const ZoneStateForgetting forgotten = memory->ForgettingOf(scope, awaited);
            if (forgotten != ZoneStateForgetting::AtDetach && !HasAuthoredPersistentId(world, holder))
                (forgotten == ZoneStateForgetting::Never ? durable : session).push_back(holder);
            continue;
        }
        const std::span<const EntityId> held = index->RecordsOf(holder);
        const HeldRecordKeeping keeping = held.empty() ? HeldRecordKeeping::None : KeepingOfHeld(world, *memory, scope, holder);
        if (keeping == HeldRecordKeeping::None)
            continue;
        records.assign(held.begin(), held.end());
        std::erase_if(records, [&](EntityId record) { return HasAuthoredPersistentId(world, record); });
        std::vector<EntityId>& into = keeping == HeldRecordKeeping::Durable ? durable : session;
        into.insert(into.end(), records.begin(), records.end());
    }
    if (durable.empty() && session.empty())
        return;
    const ZoneStateSerialization* encoding = world.TryGetResource<ZoneStateSerialization>();
    const bool encodes = encoding != nullptr && encoding->Serializers != nullptr && encoding->Context != nullptr;
    assert(encodes && "ParkHeldRecords: a zone's holders hold records but no ZoneStateSerialization can write them");
    if (!encodes)
        return;
    const std::vector<EntityId> durableClosure = HeldRecordClosure(world, *index, std::move(durable));
    const std::vector<EntityId> sessionClosure = HeldRecordClosure(world, *index, std::move(session));
    for (const std::vector<EntityId>* closure : { &durableClosure, &sessionClosure })
        for (const EntityId record : *closure)
            (void)EnsurePersistentId(world, record);
    memory->RecordHeld(scope, WriteHeldRecords(world, durableClosure, *encoding->Serializers, *encoding->Context),
                       WriteHeldRecords(world, sessionClosure, *encoding->Serializers, *encoding->Context));
    const PersistentEntityIndex::Leaving leaving(world.TryGetResource<PersistentEntityIndex>());
    for (const std::vector<EntityId>* closure : { &durableClosure, &sessionClosure })
        for (auto record = closure->rbegin(); record != closure->rend(); ++record)
            if (world.IsAlive(*record))
                world.DestroyEntity(*record);
}

void LeaveAuthoredHeldRecords(World& world, EntityId holder)
{
    const HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>();
    if (index == nullptr || !IsSimulationAuthority(world))
        return;
    const std::span<const EntityId> listed = index->RecordsOf(holder);
    const std::vector<EntityId> records(listed.begin(), listed.end());
    for (const EntityId record : records)
        if (world.IsAlive(record) && HasAuthoredPersistentId(world, record))
            LeaveAuthoredSelf(world, *index, record, Leaving::GroupAndIdentity, 0);
}

std::size_t DropRecordsAwaiting(World& world, PersistentEntityId holder)
{
    const HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>();
    if (index == nullptr || !holder.IsValid())
        return 0;
    std::size_t dropped = 0;
    for (const EntityId record : index->AwaitingRecords())
        if (world.IsAlive(record) && index->AwaitedHolderOf(record) == holder)
        {
            world.DestroyEntity(record);
            ++dropped;
        }
    return dropped;
}

void DestroyHeldRecords(World& world)
{
    HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>();
    if (index == nullptr || !IsSimulationAuthority(world))
        return;
    for (std::size_t before = index->Count() + 1; index->Count() > 0 && index->Count() < before;)
    {
        before = index->Count();
        for (const EntityId record : index->AllRecords())
            if (world.IsAlive(record) && !HasAuthoredPersistentId(world, record))
                world.DestroyEntity(record);
    }
    (void)index->TakeDeparted();
    (void)index->TakeUnsettled();
}
