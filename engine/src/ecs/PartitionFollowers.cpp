#include <ecs/PartitionFollowers.h>

#include <algorithm>
#include <cassert>
#include <cstdio>

PartitionFollowerId PartitionFollowers::Register(void* context, PartitionFollowFn follow)
{
    assert(follow != nullptr);
    const PartitionFollowerId id{ NextId++ };
    Entries.push_back(Entry{ id, context, follow });
    return id;
}

void PartitionFollowers::Unregister(PartitionFollowerId id)
{
    std::erase_if(Entries, [&](const Entry& entry) { return entry.Id == id; });
}

void PartitionFollowers::Follow(World& world, std::span<const EntityPartitionMove> moves) const
{
    // Copy so a follower that registers or unregisters does not invalidate iteration.
    const std::vector<Entry> snapshot = Entries;
    for (const Entry& entry : snapshot)
        entry.Fn(entry.Context, world, moves);
}

std::size_t DispatchPartitionMoves(World& world)
{
    constexpr int kMaxRounds = 64;
    std::size_t consumed = 0;
    for (int round = 0; round < kMaxRounds; ++round)
    {
        const std::vector<EntityPartitionMove> moves = world.ConsumePartitionMoves();
        if (moves.empty())
            return consumed;
        consumed += moves.size();
        if (const PartitionFollowers* followers = world.TryGetResource<PartitionFollowers>())
            followers->Follow(world, moves);
    }

    if (world.PendingPartitionMoves().empty())
        return consumed;

    assert(false && "partition followers kept moving entities after 64 rounds");
    std::fprintf(stderr, "PartitionFollowers exceeded %d rounds; dropping remaining %zu moves.\n",
                 kMaxRounds, world.PendingPartitionMoves().size());
    (void)world.ConsumePartitionMoves();
    return consumed;
}
