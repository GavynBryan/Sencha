#include <world/transform/PropagationOrderCache.h>

#include <algorithm>

void PropagationOrderCache::BuildChildLookup() const
{
    Children.BuiltAt = RebuildCounter;
    const auto count = static_cast<uint32_t>(Order.size());
    Children.FirstChild.assign(count + 1, count);
    Children.SeedHead.clear();
    Children.SeedNext.clear();

    // Rebuild puts the entries whose parent is outside the order first, then every other entry
    // after its parent's position, so a parent's children are one run.
    uint32_t seedCount = 0;
    EntityIndex highest = 0;
    while (seedCount < count && Order[seedCount].ParentOrderIndex == UINT32_MAX)
    {
        if (Order[seedCount].Parent.IsValid())
            highest = std::max(highest, Order[seedCount].Parent.Index);
        ++seedCount;
    }
    Children.SeedHead.assign(seedCount > 0 ? highest + 1 : 0, UINT32_MAX);
    Children.SeedNext.assign(seedCount, UINT32_MAX);
    for (uint32_t seed = seedCount; seed-- > 0;)
    {
        const EntityId parent = Order[seed].Parent;
        if (!parent.IsValid())
            continue;
        Children.SeedNext[seed] = Children.SeedHead[parent.Index];
        Children.SeedHead[parent.Index] = seed;
    }

    uint32_t child = seedCount;
    for (uint32_t parent = 0; parent < count; ++parent)
    {
        while (child < count && Order[child].ParentOrderIndex < parent)
            ++child;
        Children.FirstChild[parent] = child;
    }
}

void PropagationOrderCache::AppendDescendantsOfRoot(EntityId root, std::vector<uint32_t>& out) const
{
    if (Children.BuiltAt != RebuildCounter)
        BuildChildLookup();
    if (!root.IsValid() || root.Index >= Children.SeedHead.size())
        return;

    std::size_t visited = out.size();
    for (uint32_t seed = Children.SeedHead[root.Index]; seed != UINT32_MAX; seed = Children.SeedNext[seed])
        if (Order[seed].Parent == root)
            out.push_back(seed);
    for (; visited < out.size(); ++visited)
        for (uint32_t child = Children.FirstChild[out[visited]]; child < Children.FirstChild[out[visited] + 1];
             ++child)
            out.push_back(child);
}
