#include <math/spatial/BoundsTree.h>

#include <algorithm>
#include <cassert>
#include <numeric>

namespace
{
    constexpr std::size_t kMostItemsInLeaf = 4;

    std::size_t NodesToHold(std::size_t items)
    {
        if (items <= kMostItemsInLeaf)
            return 1;
        const std::size_t half = items / 2;
        return 1 + NodesToHold(half) + NodesToHold(items - half);
    }

    std::uint8_t WidestAxisOf(const Aabb3d& bounds)
    {
        const Vec3d extent = bounds.Extent();
        int widest = 0;
        for (int axis = 1; axis < 3; ++axis)
            if (extent[axis] > extent[widest])
                widest = axis;
        return static_cast<std::uint8_t>(widest);
    }
}

void BoundsTree::Build(std::span<const BoundsTreeItem> items)
{
    Nodes = {};
    Order.resize(items.size());
    std::iota(Order.begin(), Order.end(), 0u);
    if (items.empty())
        return;
    Nodes.reserve(NodesToHold(items.size()));
    BuildRange(items, 0, static_cast<std::uint32_t>(items.size()));
    assert(Nodes.size() == NodesToHold(items.size()) && "BuildRange keeps references into Nodes");
}

void BoundsTree::BuildRange(std::span<const BoundsTreeItem> items, std::uint32_t first, std::uint32_t count)
{
    Node& node = Nodes.emplace_back();
    node.Bounds = Aabb3d::Empty();
    for (const std::uint32_t item : std::span(Order).subspan(first, count))
        node.Bounds.ExpandToInclude(items[item].Bounds);

    if (count <= kMostItemsInLeaf)
    {
        node.FirstItem = first;
        node.ItemCount = static_cast<std::uint16_t>(count);
        return;
    }

    node.Axis = WidestAxisOf(node.Bounds);
    const int axis = node.Axis;
    const std::uint32_t half = count / 2;
    const auto begin = Order.begin() + first;
    std::nth_element(begin, begin + half, begin + count, [&](std::uint32_t a, std::uint32_t b)
                     { return items[a].Centre[axis] < items[b].Centre[axis]; });
    BuildRange(items, first, half);
    node.Right = static_cast<std::uint32_t>(Nodes.size());
    BuildRange(items, first + half, count - half);
}
