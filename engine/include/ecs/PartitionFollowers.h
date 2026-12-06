#pragma once

#include <ecs/World.h>

#include <cstdint>
#include <span>
#include <vector>

using PartitionFollowFn = void (*)(void* context, World& world, std::span<const EntityPartitionMove> moves);

struct PartitionFollowerId
{
    std::uint32_t Value = 0;

    [[nodiscard]] bool IsValid() const { return Value != 0; }
    friend bool operator==(PartitionFollowerId, PartitionFollowerId) = default;
};

// World resource; followers run on the owner thread outside any active query.
class PartitionFollowers
{
public:
    [[nodiscard]] PartitionFollowerId Register(void* context, PartitionFollowFn follow);
    void Unregister(PartitionFollowerId id);

    void Follow(World& world, std::span<const EntityPartitionMove> moves) const;
    [[nodiscard]] std::size_t Count() const { return Entries.size(); }

private:
    struct Entry
    {
        PartitionFollowerId Id;
        void* Context = nullptr;
        PartitionFollowFn Fn = nullptr;
    };
    std::vector<Entry> Entries;
    std::uint32_t NextId = 1;
};

// Drains World partition moves through registered followers until none remain.
std::size_t DispatchPartitionMoves(World& world);
