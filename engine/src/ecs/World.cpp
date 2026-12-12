#include <ecs/World.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>

namespace
{
struct AlignedScratch
{
    static constexpr std::size_t kStackBytes = 512;

    alignas(kChunkBlockAlignment) std::byte Stack[kStackBytes];
    std::byte* Heap = nullptr;
    std::size_t HeapAlign = 1;

    std::byte* Acquire(std::size_t size, std::size_t align)
    {
        if (size <= kStackBytes && align <= kChunkBlockAlignment)
            return Stack;
        HeapAlign = std::max(align, alignof(std::max_align_t));
        Heap = static_cast<std::byte*>(::operator new(size, std::align_val_t{ HeapAlign }));
        return Heap;
    }

    ~AlignedScratch()
    {
        if (Heap != nullptr)
            ::operator delete(Heap, std::align_val_t{ HeapAlign });
    }
};
} // namespace

World::World(std::shared_ptr<ChunkBlockPool> blocks)
    : ChunkBlocks(blocks ? std::move(blocks) : std::make_shared<ChunkBlockPool>())
{
}

World::~World()
{
    DrainRemoveHooks();
    Resources.Clear();
}

World::World(World&& other) noexcept
{
    MoveFrom(std::move(other));
}

World& World::operator=(World&& other) noexcept
{
    if (this != &other)
    {
        DrainRemoveHooks();
        Resources.Clear();
        MoveFrom(std::move(other));
    }
    return *this;
}

ComponentId World::GetComponentIdByType(ComponentTypeId type) const
{
    const auto it = TypeToId.find(type);
    return it == TypeToId.end() ? InvalidComponentId : it->second;
}

bool World::IsRegistered(ComponentTypeId type) const
{
    return TypeToId.contains(type);
}

EntityId World::CreateEntity(StoragePartitionId partition)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "CreateEntity called while a query/lifecycle hook is active.");
    EntityCreated = true;
    BumpStructural(partition);
    const EntityId id = Entities.Create();
    Archetype* empty = GetOrCreateArchetype(ArchetypeSignature{});
    const auto [ci, ri] = empty->AddRow(id.Index, partition, FrameCounter);
    Entities.SetLocation(id, EntityLocation{ empty->Id, ci, ri, partition });
    return id;
}

EntityId World::CreateEntityWithSignature(const ArchetypeSignature& sig)
{
    return CreateEntityWithSignature(StoragePartitionId::Default(), sig);
}

EntityId World::CreateEntityWithSignature(
    StoragePartitionId partition,
    const ArchetypeSignature& sig)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "CreateEntityWithSignature called while a query/lifecycle hook is active.");
    EntityCreated = true;
    BumpStructural(partition);
    const EntityId id = Entities.Create();
    Archetype* arch = GetOrCreateArchetype(sig);
    const auto [ci, ri] = arch->AddRow(id.Index, partition, FrameCounter);
    Entities.SetLocation(id, EntityLocation{ arch->Id, ci, ri, partition });
    return id;
}

void World::AssignEmptyEntitySignature(EntityId entity, const ArchetypeSignature& sig)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "AssignEmptyEntitySignature called while a query/lifecycle hook is active.");
    assert(Entities.IsAlive(entity));
    const EntityLocation loc = Entities.GetLocation(entity);
    assert(ArchetypeList[loc.ArchetypeId]->Signature.none());
    if (sig.none())
        return;

    BumpStructural(loc.Partition);
    Archetype* arch = GetOrCreateArchetype(sig);
    const auto [ci, ri] = arch->AddRow(entity.Index, loc.Partition, FrameCounter);
    const EntityIndex moved = ArchetypeList[loc.ArchetypeId]->RemoveRow(loc.ChunkIndex, loc.RowIndex);
    if (moved != InvalidEntityIndex)
        Entities.SetLocationByIndex(moved, loc);
    Entities.SetLocation(entity, EntityLocation{ arch->Id, ci, ri, loc.Partition });
}

bool World::InitializeComponentRaw(EntityId entity, ComponentId id, const void* value)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "InitializeComponent called while a query/lifecycle hook is active.");
    assert(Entities.IsAlive(entity));
    if (!HasComponent(entity, id))
        return false;

    const ComponentMeta& meta = ComponentMetas[id];
    if (!meta.IsTag)
    {
        assert(value != nullptr);
        void* slot = GetComponentRaw(entity, id);
        std::memcpy(slot, value, meta.Size);
        if (meta.OnAddHook != nullptr)
        {
            ScopedLifecycleHook hookScope(*this);
            meta.OnAddHook(slot, *this, entity);
        }
    }

    ProvideDerivedComponents(entity, id);
    return true;
}

bool World::ReplaceComponentRaw(EntityId entity, ComponentId id, const void* value)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "ReplaceComponentRaw called while a query/lifecycle hook is active.");
    if (id >= ComponentMetas.size())
        return false;
    const ComponentMeta& meta = ComponentMetas[id];
    if (meta.IsTag)
        return HasComponent(entity, id);

    assert(value != nullptr);
    void* slot = GetComponentRaw(entity, id);
    if (slot == nullptr)
        return false;

    AlignedScratch scratch;
    std::byte* previous = nullptr;
    if (meta.OnRemoveHook != nullptr)
    {
        previous = scratch.Acquire(meta.Size, meta.Alignment);
        std::memcpy(previous, slot, meta.Size);
    }
    std::memcpy(slot, value, meta.Size);
    if (meta.OnAddHook != nullptr)
    {
        ScopedLifecycleHook hookScope(*this);
        meta.OnAddHook(slot, *this, entity);
    }
    if (previous != nullptr)
    {
        ScopedLifecycleHook hookScope(*this);
        meta.OnRemoveHook(previous, *this, entity);
    }
    return true;
}

void World::DestroyEntity(EntityId entity)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "DestroyEntity called while a query/lifecycle hook is active — use CommandBuffer.");
    assert(Entities.IsAlive(entity));

    const EntityLocation loc = Entities.GetLocation(entity);
    Archetype& arch = *ArchetypeList[loc.ArchetypeId];
    assert(arch.Chunks[loc.ChunkIndex]->Partition == loc.Partition);
    BumpStructural(loc.Partition);

    FireRemoveHooks(entity, loc);

    const EntityIndex moved = arch.RemoveRow(loc.ChunkIndex, loc.RowIndex);
    if (moved != InvalidEntityIndex)
        Entities.SetLocationByIndex(moved, loc);

    Entities.Destroy(entity);
}

StoragePartitionId World::GetEntityPartition(EntityId entity) const
{
    const EntityLocation loc = Entities.GetLocation(entity);
    assert(ArchetypeList[loc.ArchetypeId]->Chunks[loc.ChunkIndex]->Partition == loc.Partition);
    return loc.Partition;
}

EntityId World::ResolveEntityIndex(EntityIndex index) const
{
    const EntityId entity{ index, Entities.GenerationForIndex(index) };
    assert(Entities.IsAlive(entity));
    return entity;
}

bool World::MoveEntityToPartition(EntityId entity, StoragePartitionId destination)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "MoveEntityToPartition called while a query/lifecycle hook is active.");
    assert(Entities.IsAlive(entity));

    const EntityLocation source = Entities.GetLocation(entity);
    if (source.Partition == destination)
        return false;

    Archetype& archetype = *ArchetypeList[source.ArchetypeId];
    assert(archetype.Chunks[source.ChunkIndex]->Partition == source.Partition);

    const auto [destinationChunk, destinationRow] =
        archetype.AddRow(entity.Index, destination, FrameCounter);
    MigrateRow(archetype, destinationChunk, destinationRow, archetype, source.ChunkIndex, source.RowIndex);

    const EntityIndex moved = archetype.RemoveRow(source.ChunkIndex, source.RowIndex);
    if (moved != InvalidEntityIndex)
        Entities.SetLocationByIndex(moved, source);

    Entities.SetLocation(entity, EntityLocation{ archetype.Id, destinationChunk, destinationRow, destination });

    ++StructuralCounter;
    BumpPartitionStructural(source.Partition);
    BumpPartitionStructural(destination);
    PartitionMoves.push_back(EntityPartitionMove{ entity, source.Partition, destination });
    return true;
}

size_t World::DestroyPartition(StoragePartitionId partition)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "DestroyPartition called while a query/lifecycle hook is active.");

    std::vector<EntityId> entities;
    for (const auto& archetype : ArchetypeList)
    {
        for (const auto& chunk : archetype->Chunks)
        {
            if (chunk->Partition != partition || chunk->IsEmpty())
                continue;
            for (uint32_t row = 0; row < chunk->RowCount; ++row)
            {
                const EntityIndex index = chunk->EntityIndices()[row];
                entities.push_back(EntityId{ index, Entities.GenerationForIndex(index) });
            }
        }
    }

    for (const EntityId entity : entities)
        DestroyEntity(entity);
    return entities.size();
}

std::span<const EntityPartitionMove> World::PendingPartitionMoves() const
{
    return { PartitionMoves.data(), PartitionMoves.size() };
}

std::vector<EntityPartitionMove> World::ConsumePartitionMoves()
{
    std::vector<EntityPartitionMove> result;
    result.swap(PartitionMoves);
    return result;
}

uint32_t World::ArchetypeOf(EntityId entity) const
{
    return Entities.IsAlive(entity) ? Entities.GetLocation(entity).ArchetypeId : UINT32_MAX;
}

bool World::HasComponent(EntityId entity, ComponentId id) const
{
    if (!Entities.IsAlive(entity) || id >= ComponentMetas.size())
        return false;
    return ArchetypeList[Entities.GetLocation(entity).ArchetypeId]->Signature.test(id);
}

void* World::GetComponentRaw(EntityId entity, ComponentId id)
{
    if (!Entities.IsAlive(entity) || id >= ComponentMetas.size())
        return nullptr;
    const EntityLocation loc = Entities.GetLocation(entity);
    Archetype& arch = *ArchetypeList[loc.ArchetypeId];
    if (!arch.Signature.test(id))
        return nullptr;
    Chunk* chunk = arch.Chunks[loc.ChunkIndex].get();
    const uint32_t col = chunk->FindColumn(id);
    if (col == UINT32_MAX)
        return nullptr;
    chunk->BumpColumnVersion(col, FrameCounter);
    return chunk->ColumnData(col) + loc.RowIndex * chunk->Columns[col].Stride;
}

const void* World::GetComponentRaw(EntityId entity, ComponentId id) const
{
    if (!Entities.IsAlive(entity) || id >= ComponentMetas.size())
        return nullptr;
    const EntityLocation loc = Entities.GetLocation(entity);
    const Archetype& arch = *ArchetypeList[loc.ArchetypeId];
    if (!arch.Signature.test(id))
        return nullptr;
    const Chunk* chunk = arch.Chunks[loc.ChunkIndex].get();
    const uint32_t col = chunk->FindColumn(id);
    if (col == UINT32_MAX)
        return nullptr;
    return chunk->ColumnData(col) + loc.RowIndex * chunk->Columns[col].Stride;
}

uint64_t World::StructuralVersion(StoragePartitionId partition) const
{
    return partition.Value < PartitionStructuralCounters.size()
        ? PartitionStructuralCounters[partition.Value]
        : 0;
}

uint64_t World::StructuralVersion(const StoragePartitionSet& partitions) const
{
    uint64_t digest = 0;
    for (const StoragePartitionId partition : partitions.Members())
        digest += StructuralVersion(partition);
    return digest;
}

size_t World::ChunkCount() const
{
    size_t count = 0;
    for (const auto& archetype : ArchetypeList)
        count += archetype->Chunks.size();
    return count;
}

size_t World::EmptyChunkCount() const
{
    size_t count = 0;
    for (const auto& archetype : ArchetypeList)
        for (const auto& chunk : archetype->Chunks)
            count += chunk->IsEmpty() ? 1 : 0;
    return count;
}

World::EntityChunkLocation World::LocateEntity(EntityId entity) const
{
    if (!Entities.IsAlive(entity))
        return {};
    const EntityLocation loc = Entities.GetLocation(entity);
    return { ArchetypeList[loc.ArchetypeId]->Chunks[loc.ChunkIndex].get(),
             loc.RowIndex,
             loc.Partition };
}

const ComponentMeta* World::GetMeta(ComponentId id) const
{
    return id < ComponentMetas.size() ? &ComponentMetas[id] : nullptr;
}

void World::ComponentIdsOn(EntityId entity, std::vector<ComponentId>& out) const
{
    out.clear();
    if (!Entities.IsAlive(entity))
        return;

    const EntityLocation loc = Entities.GetLocation(entity);
    const ArchetypeSignature& signature = ArchetypeList[loc.ArchetypeId]->Signature;
    for (ComponentId id = 0; id < ComponentMetas.size(); ++id)
        if (signature.test(id))
            out.push_back(id);
}

std::span<const ComponentTypeId> World::DeclaredOwedComponents(ComponentId id) const
{
    if (id >= ComponentMetas.size())
        return {};
    return ComponentMetas[id].DeclaredOwed;
}

void World::ProvideDerivedComponents(EntityId entity, ComponentId id)
{
    if (id >= ComponentMetas.size())
        return;

    const std::vector<ComponentTypeId> owed = ComponentMetas[id].DeclaredOwed;
    for (const ComponentTypeId type : owed)
    {
        const ComponentId owedId = GetComponentIdByType(type);
        if (owedId == InvalidComponentId || HasComponent(entity, owedId))
            continue;
        if (ComponentMetas[owedId].AddDefault != nullptr)
            ComponentMetas[owedId].AddDefault(*this, entity);
    }
}

void World::AddComponentRaw(
    EntityId entity,
    ComponentId id,
    const void* blob,
    size_t size)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "Structural change during active query/lifecycle hook.");
    assert(Entities.IsAlive(entity));
    assert(id < ComponentMetas.size());
    assert(size == ComponentMetas[id].Size);

    const EntityLocation loc = Entities.GetLocation(entity);
    Archetype& src = *ArchetypeList[loc.ArchetypeId];
    assert(src.Chunks[loc.ChunkIndex]->Partition == loc.Partition);
    assert(!src.Signature.test(id) && "Entity already has component.");

    ArchetypeSignature newSig = src.Signature;
    newSig.set(id);
    const EntityLocation dst = TransitionEntity(entity, newSig);

    if (size > 0 && blob != nullptr)
    {
        Chunk* ch = ArchetypeList[dst.ArchetypeId]->Chunks[dst.ChunkIndex].get();
        const uint32_t col = ch->FindColumn(id);
        assert(col != UINT32_MAX);
        std::memcpy(ch->ColumnData(col) + dst.RowIndex * size, blob, size);
    }

    FireAddHook(entity, id, *ArchetypeList[dst.ArchetypeId], dst.ChunkIndex, dst.RowIndex);
    ProvideDerivedComponents(entity, id);
}

void World::RemoveComponentRaw(EntityId entity, ComponentId id)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "Structural change during active query/lifecycle hook.");
    assert(Entities.IsAlive(entity));
    assert(id < ComponentMetas.size());

    const EntityLocation loc = Entities.GetLocation(entity);
    Archetype& src = *ArchetypeList[loc.ArchetypeId];
    assert(src.Chunks[loc.ChunkIndex]->Partition == loc.Partition);
    assert(src.Signature.test(id) && "Entity does not have component.");

    FireRemoveHook(entity, id, *src.Chunks[loc.ChunkIndex], loc.RowIndex);

    ArchetypeSignature newSig = src.Signature;
    newSig.reset(id);
    (void)TransitionEntity(entity, newSig);
}

void World::AddComponentsRawBatch(
    ComponentId id,
    const ComponentBatchItem* items,
    size_t count,
    size_t size)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "Structural change during active query/lifecycle hook.");
    assert(id < ComponentMetas.size());
    assert(size == ComponentMetas[id].Size);
    assert(ComponentMetas[id].OnAddHook == nullptr && "Batch add requires a hook-free component.");

    std::vector<BatchMove> moves;
    moves.reserve(count);

    for (size_t i = 0; i < count; ++i)
    {
        const EntityId entity = items[i].Entity;
        if (!Entities.IsAlive(entity))
            continue;

        const EntityLocation loc = Entities.GetLocation(entity);
        Archetype& src = *ArchetypeList[loc.ArchetypeId];
        assert(src.Chunks[loc.ChunkIndex]->Partition == loc.Partition);
        BumpStructural(loc.Partition);
        assert(!src.Signature.test(id) && "Entity already has component.");

        ArchetypeSignature newSig = src.Signature;
        newSig.set(id);
        Archetype* dst = GetOrCreateArchetype(newSig);

        const auto [dci, dri] = dst->AddRow(entity.Index, loc.Partition, FrameCounter);
        MigrateRow(*dst, dci, dri, src, loc.ChunkIndex, loc.RowIndex);

        if (size > 0 && items[i].Blob != nullptr)
        {
            Chunk* ch = dst->Chunks[dci].get();
            const uint32_t col = ch->FindColumn(id);
            assert(col != UINT32_MAX);
            std::memcpy(ch->ColumnData(col) + dri * size, items[i].Blob, size);
        }

        moves.push_back(BatchMove{ entity, EntityLocation{ dst->Id, dci, dri, loc.Partition } });
    }

    RemoveSourceRowsInReverse(moves);
    for (const BatchMove& move : moves)
        Entities.SetLocation(move.Entity, move.Destination);

    if (!DeclaredOwedComponents(id).empty())
        for (const BatchMove& move : moves)
            ProvideDerivedComponents(move.Entity, id);
}

void World::RemoveComponentsRawBatch(
    ComponentId id,
    const EntityId* entities,
    size_t count)
{
    assert(QueryDepth == 0 && LifecycleHookDepth == 0
           && "Structural change during active query/lifecycle hook.");
    assert(id < ComponentMetas.size());
    assert(ComponentMetas[id].OnRemoveHook == nullptr && "Batch remove requires a hook-free component.");

    std::vector<BatchMove> moves;
    moves.reserve(count);

    for (size_t i = 0; i < count; ++i)
    {
        const EntityId entity = entities[i];
        if (!Entities.IsAlive(entity))
            continue;

        const EntityLocation loc = Entities.GetLocation(entity);
        Archetype& src = *ArchetypeList[loc.ArchetypeId];
        assert(src.Chunks[loc.ChunkIndex]->Partition == loc.Partition);
        BumpStructural(loc.Partition);
        assert(src.Signature.test(id) && "Entity does not have component.");

        ArchetypeSignature newSig = src.Signature;
        newSig.reset(id);
        Archetype* dst = GetOrCreateArchetype(newSig);

        const auto [dci, dri] = dst->AddRow(entity.Index, loc.Partition, FrameCounter);
        MigrateRow(*dst, dci, dri, src, loc.ChunkIndex, loc.RowIndex);

        moves.push_back(BatchMove{ entity, EntityLocation{ dst->Id, dci, dri, loc.Partition } });
    }

    RemoveSourceRowsInReverse(moves);
    for (const BatchMove& move : moves)
        Entities.SetLocation(move.Entity, move.Destination);
}

EntityLocation World::TransitionEntity(EntityId entity, const ArchetypeSignature& targetSig)
{
    const EntityLocation loc = Entities.GetLocation(entity);
    Archetype& src = *ArchetypeList[loc.ArchetypeId];
    BumpStructural(loc.Partition);

    Archetype* dst = GetOrCreateArchetype(targetSig);
    const auto [dci, dri] = dst->AddRow(entity.Index, loc.Partition, FrameCounter);
    MigrateRow(*dst, dci, dri, src, loc.ChunkIndex, loc.RowIndex);

    const EntityIndex moved = src.RemoveRow(loc.ChunkIndex, loc.RowIndex);
    if (moved != InvalidEntityIndex)
        Entities.SetLocationByIndex(moved, loc);

    const EntityLocation newLoc{ dst->Id, dci, dri, loc.Partition };
    Entities.SetLocation(entity, newLoc);
    return newLoc;
}

void World::MoveFrom(World&& other) noexcept
{
    Entities = std::move(other.Entities);
    // Destroy replaced archetypes before swapping ChunkBlocks so they release into their own pool.
    ArchetypeList = std::move(other.ArchetypeList);
    ChunkBlocks = other.ChunkBlocks;
    HookedRemoveIdsByArchetype = std::move(other.HookedRemoveIdsByArchetype);
    SignatureToArchetype = std::move(other.SignatureToArchetype);
    ComponentMetas = std::move(other.ComponentMetas);
    TypeToId = std::move(other.TypeToId);
    NextComponentId = other.NextComponentId;
    Resources = std::move(other.Resources);
    QueryDepth = other.QueryDepth;
    LifecycleHookDepth = other.LifecycleHookDepth;
    FrameCounter = other.FrameCounter;
    StructuralCounter = other.StructuralCounter;
    RowMigrationCounter = other.RowMigrationCounter;
    LastArchetypeSignature.reset();
    LastArchetype = nullptr;
    other.LastArchetypeSignature.reset();
    other.LastArchetype = nullptr;
    PartitionStructuralCounters = std::move(other.PartitionStructuralCounters);
    PartitionMoves = std::move(other.PartitionMoves);
    EntityCreated = other.EntityCreated;

    other.QueryDepth = 0;
    other.LifecycleHookDepth = 0;
    other.EntityCreated = false;
}

void World::MigrateRow(
    Archetype& destination,
    uint32_t destinationChunk,
    uint32_t destinationRow,
    Archetype& source,
    uint32_t sourceChunk,
    uint32_t sourceRow)
{
    destination.CopySharedComponents(destinationChunk, destinationRow, source, sourceChunk, sourceRow);
    ++RowMigrationCounter;
}

void World::BumpPartitionStructural(StoragePartitionId partition)
{
    if (partition.Value >= PartitionStructuralCounters.size())
        PartitionStructuralCounters.resize(partition.Value + 1, 0);
    ++PartitionStructuralCounters[partition.Value];
}

void World::BumpStructural(StoragePartitionId partition)
{
    ++StructuralCounter;
    BumpPartitionStructural(partition);
}

void World::FireAddHook(
    EntityId entity, ComponentId id, Archetype& arch, uint32_t chunkIndex, uint32_t rowIndex)
{
    auto* onAdd = ComponentMetas[id].OnAddHook;
    if (onAdd == nullptr)
        return;

    Chunk* ch = arch.Chunks[chunkIndex].get();
    const uint32_t col = ch->FindColumn(id);
    assert(col != UINT32_MAX && "Hooked component missing its column");
    ScopedLifecycleHook hookScope(*this);
    onAdd(ch->ColumnData(col) + rowIndex * ch->Columns[col].Stride, *this, entity);
}

void World::FireRemoveHook(EntityId entity, ComponentId id, Chunk& chunk, uint32_t rowIndex)
{
    auto* onRemove = ComponentMetas[id].OnRemoveHook;
    if (onRemove == nullptr)
        return;

    const uint32_t col = chunk.FindColumn(id);
    assert(col != UINT32_MAX && "Hooked component missing its column");
    const void* ptr = chunk.ColumnData(col) + rowIndex * chunk.Columns[col].Stride;
    ScopedLifecycleHook hookScope(*this);
    onRemove(ptr, *this, entity);
}

void World::FireRemoveHooks(EntityId entity, const EntityLocation& loc)
{
    const auto& hooked = HookedRemoveIdsByArchetype[loc.ArchetypeId];
    if (hooked.empty())
        return;

    Chunk* ch = ArchetypeList[loc.ArchetypeId]->Chunks[loc.ChunkIndex].get();
    ScopedLifecycleHook hookScope(*this);
    for (const ComponentId id : hooked)
    {
        const uint32_t col = ch->FindColumn(id);
        assert(col != UINT32_MAX && "Hooked component missing its column");
        const void* ptr = ch->ColumnData(col) + loc.RowIndex * ch->Columns[col].Stride;
        ComponentMetas[id].OnRemoveHook(ptr, *this, entity);
    }
}

void World::DrainRemoveHooks()
{
    for (const auto& archPtr : ArchetypeList)
    {
        const auto& hooked = HookedRemoveIdsByArchetype[archPtr->Id];
        if (hooked.empty())
            continue;

        for (const auto& chunkPtr : archPtr->Chunks)
        {
            Chunk* ch = chunkPtr.get();
            for (uint32_t row = 0; row < ch->RowCount; ++row)
            {
                const EntityIndex index = ch->EntityIndices()[row];
                const EntityId entity{ index, Entities.GenerationForIndex(index) };
                ScopedLifecycleHook hookScope(*this);
                for (const ComponentId id : hooked)
                {
                    const uint32_t col = ch->FindColumn(id);
                    const void* ptr = ch->ColumnData(col) + row * ch->Columns[col].Stride;
                    ComponentMetas[id].OnRemoveHook(ptr, *this, entity);
                }
            }
        }
    }
}

void World::RemoveSourceRowsInReverse(const std::vector<BatchMove>& moves)
{
    for (size_t i = moves.size(); i > 0; --i)
    {
        const BatchMove& move = moves[i - 1];
        const EntityLocation current = Entities.GetLocation(move.Entity);
        Archetype& src = *ArchetypeList[current.ArchetypeId];
        const EntityIndex moved = src.RemoveRow(current.ChunkIndex, current.RowIndex);
        if (moved != InvalidEntityIndex)
            Entities.SetLocationByIndex(moved, current);
    }
}

[[noreturn]] void World::DieOfOversizedRow(std::vector<ComponentInfo> columns) const
{
    std::ranges::sort(columns, std::ranges::greater{}, &ComponentInfo::Size);
    std::size_t bytes = sizeof(EntityIndex);
    std::string largest;
    for (const ComponentInfo& column : columns)
    {
        bytes += column.Size;
        if (largest.size() < 200 && column.Size > 0)
            largest += std::string(ComponentMetas[column.Id].Name) + " " + std::to_string(column.Size) + ", ";
    }
    std::fprintf(stderr, "An entity's components need %zu bytes before padding across %zu components, more than one "
                         "%zu byte chunk can hold. Largest: %s\n",
                 bytes, columns.size(), ChunkSizeBytes, largest.c_str());
    std::abort();
}

Archetype* World::GetOrCreateArchetype(const ArchetypeSignature& sig)
{
    if (LastArchetype != nullptr && LastArchetypeSignature == sig)
        return LastArchetype;

    const auto it = SignatureToArchetype.find(sig);
    if (it != SignatureToArchetype.end())
    {
        Archetype* found = ArchetypeList[it->second].get();
        LastArchetypeSignature = sig;
        LastArchetype = found;
        return found;
    }

#ifndef NDEBUG
    for (size_t bit = ComponentMetas.size(); bit < MaxComponents; ++bit)
        assert(!sig.test(bit) && "ArchetypeSignature references an unregistered ComponentId");
#endif

    const uint32_t id = static_cast<uint32_t>(ArchetypeList.size());
    auto arch = std::make_unique<Archetype>();
    arch->Signature = sig;
    arch->Id        = id;
    arch->Blocks    = ChunkBlocks.get();

    std::vector<ComponentInfo> cols;
    std::vector<ComponentId>   hooked;
    for (const auto& meta : ComponentMetas)
    {
        if (!sig.test(meta.Id))
            continue;
        cols.push_back(ComponentInfo{ meta.Id, meta.Size, meta.Alignment });
        if (meta.OnRemoveHook != nullptr)
            hooked.push_back(meta.Id);
    }

    arch->BuildLayout(cols);
    if (!arch->RowsFitChunk())
        DieOfOversizedRow(cols);

    SignatureToArchetype[sig] = id;
    ArchetypeList.push_back(std::move(arch));
    HookedRemoveIdsByArchetype.push_back(std::move(hooked));
    LastArchetypeSignature = sig;
    LastArchetype = ArchetypeList.back().get();
    return LastArchetype;
}
