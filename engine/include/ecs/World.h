#pragma once

#include <ecs/Archetype.h>
#include <ecs/ArchetypeSignature.h>
#include <ecs/ComponentId.h>
#include <ecs/ComponentTraits.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/EntityId.h>
#include <ecs/EntityRegistry.h>
#include <ecs/ResourceStore.h>
#include <ecs/StoragePartitionId.h>
#include <ecs/StoragePartitionSet.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

class CommandBuffer;
class World;
template <typename... Accessors> class Query;

struct ComponentMeta
{
    ComponentId      Id = InvalidComponentId;
    ComponentTypeId  TypeId;
    std::string_view Name;
    size_t           Size = 0;
    size_t           Alignment = 1;
    bool             IsTag = false;

    void (*OnAddHook)(void* component, World& world, EntityId entity) = nullptr;
    void (*OnRemoveHook)(const void* component, World& world, EntityId entity) = nullptr;

    std::vector<ComponentTypeId> DeclaredOwed;
    void (*AddDefault)(World&, EntityId) = nullptr;
};

struct ComponentBatchItem
{
    EntityId    Entity;
    const void* Blob = nullptr;
};

struct EntityPartitionMove
{
    EntityId Entity;
    StoragePartitionId Previous;
    StoragePartitionId Current;
};

class World
{
    friend class CommandBuffer;

    struct ScopedLifecycleHook
    {
        explicit ScopedLifecycleHook(World& world) : W(world) { ++W.LifecycleHookDepth; }
        ~ScopedLifecycleHook() { --W.LifecycleHookDepth; }

        World& W;
    };

    struct ScopedColumnBump
    {
        ~ScopedColumnBump() { Target.BumpColumnVersion(Column, Frame); }

        Chunk&   Target;
        uint32_t Column;
        uint32_t Frame;
    };

public:
    World() = default;
    explicit World(std::shared_ptr<ChunkBlockPool> blocks);

    // Drains live component OnRemove hooks before destroying resources.
    ~World();

    World(const World&) = delete;
    World& operator=(const World&) = delete;

    World(World&& other) noexcept;
    World& operator=(World&& other) noexcept;

    // Must be called before the first entity is created in this World.
    template <typename T>
    ComponentId RegisterComponent()
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "Components must be trivially copyable.");
        static_assert(alignof(T) <= kChunkBlockAlignment,
                      "Component alignment exceeds chunk block alignment.");
        assert(!EntityCreated
               && "Component registration after entity creation is forbidden (v1).");

        const ComponentTypeId key = ResolveComponentTypeId<T>();
        const size_t size  = std::is_empty_v<T> ? 0 : sizeof(T);
        const size_t align = std::is_empty_v<T> ? 1 : alignof(T);

        constexpr bool hasOnAdd    = !std::is_empty_v<T> && ComponentHasOnAdd<T>;
        constexpr bool hasOnRemove = !std::is_empty_v<T> && ComponentHasOnRemove<T>;

        auto it = TypeToId.find(key);
        if (it != TypeToId.end())
        {
            [[maybe_unused]] const ComponentMeta& existing = ComponentMetas[it->second];
            assert(existing.Size == size && existing.Alignment == align
                   && existing.IsTag == std::is_empty_v<T>
                   && "ComponentTypeId collision: same stable name, different storage layout.");
            assert(existing.DeclaredOwed == DeclaredOwedIds<T>()
                   && "Component registered twice with different DerivedComponents.");
            assert((existing.OnAddHook != nullptr) == hasOnAdd
                   && (existing.OnRemoveHook != nullptr) == hasOnRemove
                   && "Component registered twice with different lifecycle hooks.");
            return it->second;
        }

        assert(NextComponentId < static_cast<ComponentId>(MaxComponents)
               && "Component budget (256) exceeded.");

        const ComponentId id = NextComponentId++;
        TypeToId[key] = id;

        ComponentMeta meta{};
        meta.Id        = id;
        meta.TypeId    = key;
        meta.Name      = ResolveComponentName<T>();
        meta.Size      = size;
        meta.Alignment = align;
        meta.IsTag     = std::is_empty_v<T>;
        if constexpr (hasOnAdd)
        {
            meta.OnAddHook = [](void* ptr, World& w, EntityId e) {
                ComponentTraits<T>::OnAdd(*static_cast<T*>(ptr), w, e);
            };
        }
        if constexpr (hasOnRemove)
        {
            meta.OnRemoveHook = [](const void* ptr, World& w, EntityId e) {
                ComponentTraits<T>::OnRemove(*static_cast<const T*>(ptr), w, e);
            };
        }
        meta.DeclaredOwed = DeclaredOwedIds<T>();
        meta.AddDefault = [](World& world, EntityId entity) {
            world.AddComponent<T>(entity, T{});
        };
        ComponentMetas.push_back(std::move(meta));
        return id;
    }

    template <typename T>
    ComponentId GetComponentId() const
    {
        const ComponentId id = GetComponentIdByType(ResolveComponentTypeId<T>());
        assert(id != InvalidComponentId && "Component type not registered");
        return id;
    }

    template <typename T>
    bool IsRegistered() const
    {
        return IsRegistered(ResolveComponentTypeId<T>());
    }

    ComponentId GetComponentIdByType(ComponentTypeId type) const;
    bool IsRegistered(ComponentTypeId type) const;

    EntityId CreateEntity(StoragePartitionId partition = StoragePartitionId::Default());

    // Caller must initialize every non-tag column in sig before observation.
    EntityId CreateEntityWithSignature(const ArchetypeSignature& sig);
    EntityId CreateEntityWithSignature(
        StoragePartitionId partition,
        const ArchetypeSignature& sig);

    void AssignEmptyEntitySignature(EntityId entity, const ArchetypeSignature& sig);

    template <typename T>
    bool InitializeComponent(EntityId entity, const T& value = T{})
    {
        assert(QueryDepth == 0 && LifecycleHookDepth == 0
               && "InitializeComponent called while a query/lifecycle hook is active.");
        assert(Entities.IsAlive(entity));

        const ComponentId id = GetComponentId<T>();
        if constexpr (std::is_empty_v<T>)
        {
            const EntityLocation loc = Entities.GetLocation(entity);
            if (!ArchetypeList[loc.ArchetypeId]->Signature.test(id))
                return false;
        }
        else
        {
            T* slot = TryGet<T>(entity);
            if (slot == nullptr)
                return false;

            std::memcpy(slot, &value, sizeof(T));
            if (auto* onAdd = ComponentMetas[id].OnAddHook)
            {
                ScopedLifecycleHook hookScope(*this);
                onAdd(slot, *this, entity);
            }
        }

        ProvideDerivedComponents(entity, id);
        return true;
    }

    // Overwrites T in place, firing new OnAdd before old OnRemove so shared handles stay alive.
    template <typename T>
    bool ReplaceComponent(EntityId entity, const T& value)
    {
        static_assert(!std::is_empty_v<T>, "a tag has no value to replace");
        assert(QueryDepth == 0 && LifecycleHookDepth == 0
               && "ReplaceComponent called while a query/lifecycle hook is active.");
        T* slot = TryGet<T>(entity);
        if (slot == nullptr)
            return false;

        const ComponentMeta& meta = ComponentMetas[GetComponentId<T>()];
        const T previous = *slot;
        *slot = value;
        if (meta.OnAddHook != nullptr)
        {
            ScopedLifecycleHook hookScope(*this);
            meta.OnAddHook(slot, *this, entity);
        }
        if (meta.OnRemoveHook != nullptr)
        {
            ScopedLifecycleHook hookScope(*this);
            meta.OnRemoveHook(&previous, *this, entity);
        }
        return true;
    }

    bool ReplaceComponentRaw(EntityId entity, ComponentId id, const void* value);

    void DestroyEntity(EntityId entity);

    StoragePartitionId GetEntityPartition(EntityId entity) const;
    EntityId ResolveEntityIndex(EntityIndex index) const;

    bool MoveEntityToPartition(EntityId entity, StoragePartitionId destination);
    size_t DestroyPartition(StoragePartitionId partition);

    std::span<const EntityPartitionMove> PendingPartitionMoves() const;
    std::vector<EntityPartitionMove> ConsumePartitionMoves();

    template <typename T>
    void AddComponent(EntityId entity, const T& value = T{})
    {
        assert(QueryDepth == 0 && LifecycleHookDepth == 0
               && "AddComponent called while a query/lifecycle hook is active — use CommandBuffer.");
        assert(Entities.IsAlive(entity));

        const ComponentId id = GetComponentId<T>();
        const EntityLocation loc = Entities.GetLocation(entity);
        Archetype& src = *ArchetypeList[loc.ArchetypeId];
        assert(src.Chunks[loc.ChunkIndex]->Partition == loc.Partition);
        assert(!src.Signature.test(id) && "Entity already has component T.");

        ArchetypeSignature newSig = src.Signature;
        newSig.set(id);
        const EntityLocation dst = TransitionEntity(entity, newSig);

        if constexpr (!std::is_empty_v<T>)
            ArchetypeList[dst.ArchetypeId]->WriteComponent(dst.ChunkIndex, dst.RowIndex, id, value);

        FireAddHook(entity, id, *ArchetypeList[dst.ArchetypeId], dst.ChunkIndex, dst.RowIndex);
        ProvideDerivedComponents(entity, id);
    }

    template <typename T>
    void RemoveComponent(EntityId entity)
    {
        assert(QueryDepth == 0 && LifecycleHookDepth == 0
               && "RemoveComponent called while a query/lifecycle hook is active — use CommandBuffer.");
        assert(Entities.IsAlive(entity));

        const ComponentId id = GetComponentId<T>();
        const EntityLocation loc = Entities.GetLocation(entity);
        Archetype& src = *ArchetypeList[loc.ArchetypeId];
        assert(src.Chunks[loc.ChunkIndex]->Partition == loc.Partition);
        assert(src.Signature.test(id) && "Entity does not have component T.");

        FireRemoveHook(entity, id, *src.Chunks[loc.ChunkIndex], loc.RowIndex);

        ArchetypeSignature newSig = src.Signature;
        newSig.reset(id);
        (void)TransitionEntity(entity, newSig);
    }

    // Non-const TryGet bumps the column version conservatively; use const TryGet for reads.
    template <typename T>
    T* TryGet(EntityId entity)
    {
        if (!Entities.IsAlive(entity)) return nullptr;
        const ComponentId id = GetComponentIdByType(ResolveComponentTypeId<T>());
        if (id == InvalidComponentId) return nullptr;
        return static_cast<T*>(GetComponentRaw(entity, id));
    }

    template <typename T>
    const T* TryGet(EntityId entity) const
    {
        if (!Entities.IsAlive(entity)) return nullptr;
        const ComponentId id = GetComponentIdByType(ResolveComponentTypeId<T>());
        if (id == InvalidComponentId) return nullptr;
        return static_cast<const T*>(GetComponentRaw(entity, id));
    }

    template <typename T>
    bool HasComponent(EntityId entity) const
    {
        if (!Entities.IsAlive(entity)) return false;
        const ComponentId id = GetComponentIdByType(ResolveComponentTypeId<T>());
        return id != InvalidComponentId && HasComponent(entity, id);
    }

    [[nodiscard]] uint32_t ArchetypeOf(EntityId entity) const;
    bool HasComponent(EntityId entity, ComponentId id) const;

    // Non-const GetComponentRaw bumps the column version; returns null if dead/absent/tag.
    void* GetComponentRaw(EntityId entity, ComponentId id);
    const void* GetComponentRaw(EntityId entity, ComponentId id) const;

    // Non-const ForEachComponent bumps visited chunks conservatively; both push QueryScope.
    template <typename T, typename F>
    void ForEachComponent(F&& fn)
    {
        static_assert(!std::is_empty_v<T>, "ForEachComponent requires a non-tag component");
        const ComponentId id = GetComponentIdByType(ResolveComponentTypeId<T>());
        if (id == InvalidComponentId)
            return;

        const QueryScope queryScope(*this);
        for (auto& archPtr : ArchetypeList)
        {
            Archetype& arch = *archPtr;
            if (!arch.Signature.test(id))
                continue;

            for (auto& chunkPtr : arch.Chunks)
            {
                Chunk& chunk = *chunkPtr;
                if (chunk.IsEmpty())
                    continue;

                const uint32_t col = chunk.FindColumn(id);
                if (col == UINT32_MAX)
                    continue;

                const ScopedColumnBump bump{ chunk, col, FrameCounter };
                auto values = chunk.ColumnSpan<T>(col);
                const EntityIndex* entities = chunk.EntityIndices();
                for (uint32_t row = 0; row < chunk.RowCount; ++row)
                    fn(EntityId{ entities[row], GenerationForIndex(entities[row]) }, values[row]);
            }
        }
    }

    template <typename T, typename F>
    void ForEachComponent(F&& fn) const
    {
        static_assert(!std::is_empty_v<T>, "ForEachComponent requires a non-tag component");
        const ComponentId id = GetComponentIdByType(ResolveComponentTypeId<T>());
        if (id == InvalidComponentId)
            return;

        const QueryScope queryScope(*this);
        for (const auto& archPtr : ArchetypeList)
        {
            const Archetype& arch = *archPtr;
            if (!arch.Signature.test(id))
                continue;

            for (const auto& chunkPtr : arch.Chunks)
            {
                const Chunk& chunk = *chunkPtr;
                if (chunk.IsEmpty())
                    continue;

                const uint32_t col = chunk.FindColumn(id);
                if (col == UINT32_MAX)
                    continue;

                auto values = chunk.ColumnSpan<T>(col);
                const EntityIndex* entities = chunk.EntityIndices();
                for (uint32_t row = 0; row < chunk.RowCount; ++row)
                    fn(EntityId{ entities[row], GenerationForIndex(entities[row]) }, values[row]);
            }
        }
    }

    template <typename T>
    size_t CountComponents() const
    {
        const ComponentId id = GetComponentIdByType(ResolveComponentTypeId<T>());
        if (id == InvalidComponentId)
            return 0;

        size_t count = 0;
        for (const auto& archPtr : ArchetypeList)
        {
            if (!archPtr->Signature.test(id))
                continue;
            for (const auto& chunkPtr : archPtr->Chunks)
                count += chunkPtr->RowCount;
        }
        return count;
    }

    std::vector<std::unique_ptr<Archetype>>&       GetArchetypes()       { return ArchetypeList; }
    const std::vector<std::unique_ptr<Archetype>>& GetArchetypes() const { return ArchetypeList; }

    void PushQueryScope()   const { ++QueryDepth; }
    void PopQueryScope()    const { assert(QueryDepth > 0); --QueryDepth; }
    bool InQueryScope()     const { return QueryDepth > 0; }

    struct QueryScope
    {
        explicit QueryScope(const World& world) : W(world) { W.PushQueryScope(); }
        ~QueryScope() { W.PopQueryScope(); }

        QueryScope(const QueryScope&) = delete;
        QueryScope& operator=(const QueryScope&) = delete;

        const World& W;
    };

    uint32_t CurrentFrame() const { return FrameCounter; }
    void AdvanceFrame()           { ++FrameCounter; }

    uint64_t StructuralVersion() const { return StructuralCounter; }
    uint64_t StructuralVersion(StoragePartitionId partition) const;
    uint64_t StructuralVersion(const StoragePartitionSet& partitions) const;

    uint64_t RowMigrationCount() const { return RowMigrationCounter; }
    [[nodiscard]] ChunkBlockPool::Counters ChunkBlockStats() const { return ChunkBlocks->Stats(); }
    size_t ChunkCount() const;
    size_t EmptyChunkCount() const;

    struct EntityChunkLocation
    {
        Chunk*             ChunkPtr  = nullptr;
        uint32_t           Row       = 0;
        StoragePartitionId Partition = StoragePartitionId::Default();
    };

    // Pure address resolution (no column version bump); pair with StructuralVersion().
    EntityChunkLocation LocateEntity(EntityId entity) const;

    template <typename T, typename... Args>
    T& AddResource(Args&&... args)
    {
        return Resources.Add<T>(std::forward<Args>(args)...);
    }

    template <typename T>
    T& SetResource(T value)
    {
        return Resources.Set<T>(std::move(value));
    }

    template <typename T>
    T& GetResource()
    {
        return Resources.Get<T>();
    }

    template <typename T>
    const T& GetResource() const
    {
        return Resources.Get<T>();
    }

    template <typename T>
    T* TryGetResource()
    {
        return Resources.TryGet<T>();
    }

    template <typename T>
    const T* TryGetResource() const
    {
        return Resources.TryGet<T>();
    }

    template <typename T>
    bool HasResource() const
    {
        return Resources.Has<T>();
    }

    bool   IsAlive(EntityId entity) const { return Entities.IsAlive(entity); }
    size_t EntityCount()            const { return Entities.Count(); }
    std::vector<EntityId> GetAliveEntities() const { return Entities.GetAliveEntities(); }

    const ComponentMeta* GetMeta(ComponentId id) const;
    [[nodiscard]] std::size_t RegisteredComponentCount() const { return ComponentMetas.size(); }

    void ComponentIdsOn(EntityId entity, std::vector<ComponentId>& out) const;
    [[nodiscard]] std::span<const ComponentTypeId> DeclaredOwedComponents(ComponentId id) const;

    void ProvideDerivedComponents(EntityId entity, ComponentId id);

    void AddComponentRaw(
        EntityId entity,
        ComponentId id,
        const void* blob,
        size_t size,
        size_t align = 1);

    void RemoveComponentRaw(EntityId entity, ComponentId id);

private:
    struct SigHash
    {
        size_t operator()(const ArchetypeSignature& s) const noexcept
        {
            static constexpr size_t kFnvOffset = 14695981039346656037ULL;
            static constexpr size_t kFnvPrime  = 1099511628211ULL;
            static constexpr size_t kWords     = (MaxComponents + 63) / 64;
            const ArchetypeSignature wordMask(~0ULL);
            size_t h = kFnvOffset;
            for (size_t word = 0; word < kWords; ++word)
            {
                const uint64_t w = ((s >> (word * 64)) & wordMask).to_ullong();
                for (int b = 0; b < 8; ++b)
                {
                    h ^= static_cast<uint8_t>(w >> (b * 8));
                    h *= kFnvPrime;
                }
            }
            return h;
        }
    };

    struct BatchMove
    {
        EntityId       Entity;
        EntityLocation Destination;
    };

    void AddComponentsRawBatch(
        ComponentId id,
        const ComponentBatchItem* items,
        size_t count,
        size_t size);

    void RemoveComponentsRawBatch(
        ComponentId id,
        const EntityId* entities,
        size_t count);

    EntityLocation TransitionEntity(EntityId entity, const ArchetypeSignature& targetSig);

    void MoveFrom(World&& other) noexcept;

    uint32_t GenerationForIndex(EntityIndex index) const
    {
        return Entities.GenerationForIndex(index);
    }

    void MigrateRow(
        Archetype& destination,
        uint32_t destinationChunk,
        uint32_t destinationRow,
        Archetype& source,
        uint32_t sourceChunk,
        uint32_t sourceRow);

    void BumpPartitionStructural(StoragePartitionId partition);
    void BumpStructural(StoragePartitionId partition);

    void FireAddHook(
        EntityId entity, ComponentId id, Archetype& arch, uint32_t chunkIndex, uint32_t rowIndex);
    void FireRemoveHook(EntityId entity, ComponentId id, Chunk& chunk, uint32_t rowIndex);
    void FireRemoveHooks(EntityId entity, const EntityLocation& loc);
    void DrainRemoveHooks();

    void RemoveSourceRowsInReverse(const std::vector<BatchMove>& moves);

    [[noreturn]] void DieOfOversizedRow(std::vector<ComponentInfo> columns) const;
    Archetype* GetOrCreateArchetype(const ArchetypeSignature& sig);

    EntityRegistry Entities;
    // Declared before ArchetypeList so the pool outlives archetypes during destruction.
    std::shared_ptr<ChunkBlockPool> ChunkBlocks = std::make_shared<ChunkBlockPool>();
    std::vector<std::unique_ptr<Archetype>> ArchetypeList;
    std::vector<std::vector<ComponentId>>   HookedRemoveIdsByArchetype;

    std::unordered_map<ArchetypeSignature, uint32_t, SigHash> SignatureToArchetype;

    std::vector<ComponentMeta>                       ComponentMetas;
    std::unordered_map<ComponentTypeId, ComponentId> TypeToId;
    ComponentId NextComponentId = 0;

    ResourceStore Resources;

    mutable uint32_t QueryDepth = 0;
    uint32_t LifecycleHookDepth = 0;
    // Frame 0 is the "never written" column sentinel; live frames start at 1.
    uint32_t FrameCounter = 1;
    uint64_t StructuralCounter = 0;
    uint64_t RowMigrationCounter = 0;
    ArchetypeSignature LastArchetypeSignature;
    Archetype* LastArchetype = nullptr;
    std::vector<uint64_t> PartitionStructuralCounters{ 0 };
    std::vector<EntityPartitionMove> PartitionMoves;
    bool EntityCreated = false;
};
