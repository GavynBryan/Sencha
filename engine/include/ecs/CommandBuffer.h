#pragma once

#include <ecs/ComponentId.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <ecs/World.h>

#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <type_traits>
#include <vector>

enum class CommandKind : uint8_t
{
    AddComponent,
    RemoveComponent,
    DestroyEntity,
    CreateEntity,
};

struct ComponentPayload
{
    ComponentId Id         = InvalidComponentId;
    size_t      Size       = 0;
    size_t      DataOffset = 0;
    bool        HasData    = false;

    ComponentPayload() = default;
};

// Handle for an entity queued by CreateEntity; valid only until Flush or Clear.
struct PendingEntity
{
    static constexpr std::uint32_t InvalidOrdinal =
        std::numeric_limits<std::uint32_t>::max();

    std::uint32_t Ordinal = InvalidOrdinal;
    std::uint32_t Epoch   = 0;

    [[nodiscard]] bool IsValid() const { return Ordinal != InvalidOrdinal; }
    friend bool operator==(PendingEntity, PendingEntity) = default;
};

struct Command
{
    CommandKind        Kind;
    EntityId           Entity;
    ComponentPayload   Payload;
    StoragePartitionId Partition      = StoragePartitionId::Default();
    std::uint32_t      PendingOrdinal = PendingEntity::InvalidOrdinal;

    Command() = default;
    Command(Command&&) = default;
    Command& operator=(Command&&) = default;
};

// Records structural ECS mutations during queries and flushes them in record order.
class CommandBuffer
{
public:
    explicit CommandBuffer(World& world) : W(&world) {}

    template <typename T>
    void AddComponent(EntityId entity, const T& value = T{})
    {
        Command cmd = RecordAddComponent<T>(value);
        cmd.Entity = entity;
        Commands.push_back(std::move(cmd));
    }

    template <typename T>
    void AddComponent(PendingEntity entity, const T& value = T{})
    {
        Command cmd = RecordAddComponent<T>(value);
        cmd.PendingOrdinal = OrdinalOf(entity);
        Commands.push_back(std::move(cmd));
    }

    template <typename T>
    void RemoveComponent(EntityId entity)
    {
        Command cmd;
        cmd.Kind         = CommandKind::RemoveComponent;
        cmd.Entity       = entity;
        cmd.Payload.Id   = W->template GetComponentId<T>();
        cmd.Payload.Size = std::is_empty_v<T> ? 0 : sizeof(T);
        Commands.push_back(std::move(cmd));
    }

    void DestroyEntity(EntityId entity)
    {
        Command cmd;
        cmd.Kind   = CommandKind::DestroyEntity;
        cmd.Entity = entity;
        Commands.push_back(std::move(cmd));
    }

    PendingEntity CreateEntity(StoragePartitionId partition = StoragePartitionId::Default())
    {
        Command cmd;
        cmd.Kind           = CommandKind::CreateEntity;
        cmd.Partition      = partition;
        cmd.PendingOrdinal = PendingCount;
        Commands.push_back(std::move(cmd));
        return PendingEntity{ PendingCount++, Epoch };
    }

    // Must be called outside any active query or lifecycle hook.
    void Flush();

    bool   IsEmpty() const { return Commands.empty(); }
    size_t Count()   const { return Commands.size(); }

    void Clear()
    {
        Commands.clear();
        PayloadArena.clear();
        EndRecording();
    }

private:
    World*               W;
    std::vector<Command> Commands;
    std::vector<uint8_t> PayloadArena;

    struct RunClaim
    {
        std::uint32_t Run  = 0;
        std::uint32_t Item = 0;
    };
    std::vector<RunClaim> RunClaims;
    std::uint32_t CurrentRun = 0;

    void BeginRun();
    [[nodiscard]] std::optional<std::uint32_t> ClaimForRun(EntityId entity, std::uint32_t item);

    std::uint32_t PendingCount = 0;
    std::uint32_t Epoch        = 1;

    void EndRecording()
    {
        PendingCount = 0;
        ++Epoch;
        if (Epoch == 0)
            Epoch = 1;
    }

    std::uint32_t OrdinalOf(PendingEntity entity) const
    {
        assert(entity.IsValid()
               && "PendingEntity was never returned by CreateEntity.");
        assert(entity.Epoch == Epoch
               && "PendingEntity belongs to an earlier recording (invalidated by Flush or Clear).");
        assert(entity.Ordinal < PendingCount);
        return entity.Ordinal;
    }

    template <typename T>
    Command RecordAddComponent(const T& value)
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "Components must be trivially copyable.");
        Command cmd;
        cmd.Kind         = CommandKind::AddComponent;
        cmd.Payload.Id   = W->template GetComponentId<T>();
        cmd.Payload.Size = std::is_empty_v<T> ? 0 : sizeof(T);

        if constexpr (!std::is_empty_v<T>)
        {
            cmd.Payload.HasData = true;
            cmd.Payload.DataOffset = StorePayload(&value, sizeof(T), alignof(T));
        }
        return cmd;
    }

    size_t StorePayload(const void* data, size_t size, size_t align)
    {
        const size_t mask = align - 1;
        const size_t offset = (PayloadArena.size() + mask) & ~mask;
        if (offset + size > PayloadArena.size())
            PayloadArena.resize(offset + size);
        std::memcpy(PayloadArena.data() + offset, data, size);
        return offset;
    }
};
