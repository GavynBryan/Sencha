#include <world/transform/TransformHierarchy.h>

#include <ecs/PartitionFollowers.h>
#include <ecs/World.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace
{
    using ChildrenOf = std::unordered_map<EntityId, std::vector<EntityId>, EntityIdHash>;

    void AppendSubtree(const ChildrenOf& children, EntityId entity, std::vector<EntityId>& out)
    {
        out.push_back(entity);
        if (const auto found = children.find(entity); found != children.end())
            for (const EntityId child : found->second)
                AppendSubtree(children, child, out);
    }

    struct ParentFollower
    {
        PartitionFollowerId Id;
    };

    void FollowParents(void*, World& world, std::span<const EntityPartitionMove> moves)
    {
        std::vector<EntityId> roots;
        roots.reserve(moves.size());
        for (const EntityPartitionMove& move : moves)
            if (world.IsAlive(move.Entity))
                roots.push_back(move.Entity);
        std::vector<EntityId> descendants;
        AppendDescendants(world, roots, descendants);
        for (const EntityId child : descendants)
        {
            const Parent* parent = world.TryGet<Parent>(child);
            if (parent != nullptr && world.IsAlive(parent->Entity)
                && world.GetEntityPartition(child) != world.GetEntityPartition(parent->Entity))
                (void)world.MoveEntityToPartition(child, world.GetEntityPartition(parent->Entity));
        }
    }
}

std::vector<EntityId> RootAndDescendants(const World& world, EntityId root)
{
    ChildrenOf children;
    if (world.IsRegistered<Parent>())
        world.ForEachComponent<Parent>(
            [&](EntityId child, const Parent& parent) { children[parent.Entity].push_back(child); });
    std::vector<EntityId> group;
    AppendSubtree(children, root, group);
    return group;
}

void AppendDescendants(const World& world, std::span<const EntityId> roots, std::vector<EntityId>& out)
{
    if (roots.empty() || !world.IsRegistered<Parent>())
        return;
    std::vector<std::pair<EntityId, EntityId>> edges;
    world.ForEachComponent<Parent>([&](EntityId child, const Parent& parent) {
        edges.emplace_back(parent.Entity, child);
    });
    if (edges.empty())
        return;
    std::sort(edges.begin(), edges.end());

    const std::size_t first = out.size();
    out.insert(out.end(), roots.begin(), roots.end());
    // Each edge is taken at most once, which also ends a malformed Parent cycle.
    const std::size_t bound = first + roots.size() + edges.size();
    for (std::size_t next = first; next < out.size() && out.size() < bound; ++next)
    {
        const EntityId parent = out[next];
        auto at = std::lower_bound(edges.begin(), edges.end(), parent,
                                   [](const std::pair<EntityId, EntityId>& edge, EntityId key) { return edge.first < key; });
        for (; at != edges.end() && at->first == parent && out.size() < bound; ++at)
            out.push_back(at->second);
    }
    out.erase(out.begin() + static_cast<std::ptrdiff_t>(first),
              out.begin() + static_cast<std::ptrdiff_t>(first + roots.size()));
}

void InstallParentFollower(World& world)
{
    if (world.HasResource<ParentFollower>())
        return;
    PartitionFollowers& followers = world.HasResource<PartitionFollowers>() ? world.GetResource<PartitionFollowers>()
                                                                            : world.AddResource<PartitionFollowers>();
    world.AddResource<ParentFollower>(ParentFollower{ followers.Register(nullptr, &FollowParents) });
}
