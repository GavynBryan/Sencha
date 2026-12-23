#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/AabbDistance.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

struct BoundsTreeItem
{
    Aabb3d Bounds;
    Vec3d Centre; // where it counts as standing when a group of items is halved
};

// A tree for finding a few of many things by where they are. It keeps bounds and the items' indices in
// the span it was built from; whoever built it keeps the items. Built once and then only read.
//
// A visit is called for every item that matches and for some that do not, so it tests each item itself.
class BoundsTree
{
public:
    void Build(std::span<const BoundsTreeItem> items);

    // Items whose bounds meet `bounds`, in no order that means anything.
    template <typename Visit>
    void VisitMeeting(const Aabb3d& bounds, const Visit& visit) const;

    // Items nearer to `point` than reach(), the nearer groups first. A visit may make reach() smaller.
    template <typename Reach, typename Visit>
    void VisitNear(const Vec3d& point, const Reach& reach, const Visit& visit) const;

    // Items that origin + t * direction meets for t from minT to reach(), the nearer groups first. A visit
    // may make reach() smaller, and returns false to end the walk.
    template <typename Reach, typename Visit>
    void VisitAlong(const Vec3d& origin, const Vec3d& direction, double minT, const Reach& reach,
                    const Visit& visit) const;

    [[nodiscard]] std::size_t Bytes() const { return Nodes.size() * sizeof(Node) + Order.size() * sizeof(Order[0]); }

private:
    struct Node
    {
        Aabb3d Bounds;
        std::uint32_t Right = 0;     // the half further along Axis; the other half is the next node
        std::uint32_t FirstItem = 0; // a leaf's first entry in Order
        std::uint16_t ItemCount = 0; // zero unless a leaf
        std::uint8_t Axis = 0;
    };

    // Each halving leaves one node waiting, and an index of 32 bits can be halved 32 times.
    static constexpr std::size_t kMostWaiting = 33;

    void BuildRange(std::span<const BoundsTreeItem> items, std::uint32_t first, std::uint32_t count);

    static Vec3d ReciprocalOf(const Vec3d& direction);
    static bool SegmentMeets(const Aabb3d& box, const Vec3d& origin, const Vec3d& reciprocal, double minT, double maxT);

    // Enters the nodes whose bounds pass `enters`. leftFirst(node, left, right) picks the half entered first.
    template <typename Enters, typename LeftFirst, typename Visit>
    void Walk(const Enters& enters, const LeftFirst& leftFirst, const Visit& visit) const;

    std::vector<Node> Nodes;
    std::vector<std::uint32_t> Order; // item indices, a leaf's side by side
};

// A zero component gets a huge reciprocal. Along that axis the line then meets the box everywhere when its
// origin is between the box's sides, and nowhere when it is not.
inline Vec3d BoundsTree::ReciprocalOf(const Vec3d& direction)
{
    Vec3d reciprocal;
    for (int axis = 0; axis < 3; ++axis)
    {
        const double d = direction[axis];
        reciprocal[axis] = static_cast<float>((d > 0.0 || d < 0.0) ? 1.0 / d : 1e30);
    }
    return reciprocal;
}

inline bool BoundsTree::SegmentMeets(const Aabb3d& box, const Vec3d& origin, const Vec3d& reciprocal, double minT,
                                     double maxT)
{
    for (int axis = 0; axis < 3; ++axis)
    {
        double enter = (box.Min[axis] - origin[axis]) * reciprocal[axis];
        double leave = (box.Max[axis] - origin[axis]) * reciprocal[axis];
        if (enter > leave)
            std::swap(enter, leave);
        minT = enter > minT ? enter : minT;
        maxT = leave < maxT ? leave : maxT;
        if (minT > maxT)
            return false;
    }
    return true;
}

template <typename Enters, typename LeftFirst, typename Visit>
void BoundsTree::Walk(const Enters& enters, const LeftFirst& leftFirst, const Visit& visit) const
{
    if (Nodes.empty())
        return;
    std::array<std::uint32_t, kMostWaiting> waiting{};
    std::size_t count = 0;
    waiting[count++] = 0;
    while (count > 0)
    {
        const std::uint32_t index = waiting[--count];
        const Node& node = Nodes[index];
        if (!enters(node.Bounds))
            continue;

        for (std::uint32_t i = 0; i < node.ItemCount; ++i)
            if (!visit(Order[node.FirstItem + i]))
                return;
        if (node.ItemCount > 0)
            continue;

        const std::uint32_t left = index + 1;
        const bool enterLeftFirst = leftFirst(node, Nodes[left], Nodes[node.Right]);
        waiting[count++] = enterLeftFirst ? node.Right : left;
        waiting[count++] = enterLeftFirst ? left : node.Right;
    }
}

template <typename Visit>
void BoundsTree::VisitMeeting(const Aabb3d& bounds, const Visit& visit) const
{
    Walk([&](const Aabb3d& box) { return box.Intersects(bounds); },
         [](const Node&, const Node&, const Node&) { return true; },
         [&](std::uint32_t item) { visit(item); return true; });
}

template <typename Reach, typename Visit>
void BoundsTree::VisitNear(const Vec3d& point, const Reach& reach, const Visit& visit) const
{
    Walk([&](const Aabb3d& box) { return DistanceToBounds(point, box) < reach(); },
         [&](const Node&, const Node& left, const Node& right)
         { return DistanceToBounds(point, left.Bounds) <= DistanceToBounds(point, right.Bounds); },
         [&](std::uint32_t item) { visit(item); return true; });
}

template <typename Reach, typename Visit>
void BoundsTree::VisitAlong(const Vec3d& origin, const Vec3d& direction, double minT, const Reach& reach,
                            const Visit& visit) const
{
    const Vec3d reciprocal = ReciprocalOf(direction);
    Walk([&](const Aabb3d& box) { return SegmentMeets(box, origin, reciprocal, minT, reach()); },
         [&](const Node& node, const Node&, const Node&) { return direction[node.Axis] >= 0.0f; }, visit);
}
