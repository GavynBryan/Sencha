#include <world/transform/TransformHierarchy.h>

#include <ecs/PartitionFollowers.h>
#include <ecs/World.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <utility>

namespace
{
    struct ParentFollower
    {
        PartitionFollowerId Id;
    };

    void FollowParents(void*, World& world, std::span<const EntityPartitionMove> moves)
    {
        if (!world.IsRegistered<Parent>())
            return;
        std::vector<EntityId> roots;
        roots.reserve(moves.size());
        for (const EntityPartitionMove& move : moves)
            if (world.IsAlive(move.Entity))
                roots.push_back(move.Entity);
        for (const EntityId child : RootAndDescendants(world, roots))
        {
            const Parent* parent = world.TryGet<Parent>(child);
            if (parent != nullptr && world.IsAlive(parent->Entity)
                && world.GetEntityPartition(child) != world.GetEntityPartition(parent->Entity))
                (void)world.MoveEntityToPartition(child, world.GetEntityPartition(parent->Entity));
        }
    }
}

std::vector<EntityId> RootAndDescendants(const World& world, std::span<const EntityId> roots)
{
    std::vector<EntityId> out(roots.begin(), roots.end());
    if (roots.empty() || !world.IsRegistered<Parent>())
        return out;
    std::vector<std::pair<EntityId, EntityId>> edges;
    world.ForEachComponent<Parent>([&](EntityId child, const Parent& parent) {
        edges.emplace_back(parent.Entity, child);
    });
    std::sort(edges.begin(), edges.end());

    // Each edge is taken at most once, which also ends a malformed Parent cycle.
    const std::size_t bound = roots.size() + edges.size();
    for (std::size_t next = 0; next < out.size() && out.size() < bound; ++next)
    {
        const EntityId parent = out[next];
        auto at = std::lower_bound(edges.begin(), edges.end(), parent,
                                   [](const std::pair<EntityId, EntityId>& edge, EntityId key) { return edge.first < key; });
        for (; at != edges.end() && at->first == parent && out.size() < bound; ++at)
            out.push_back(at->second);
    }
    return out;
}

void InstallParentFollower(World& world)
{
    if (world.HasResource<ParentFollower>())
        return;
    PartitionFollowers& followers = world.HasResource<PartitionFollowers>() ? world.GetResource<PartitionFollowers>()
                                                                            : world.AddResource<PartitionFollowers>();
    world.AddResource<ParentFollower>(ParentFollower{ followers.Register(nullptr, &FollowParents) });
}
