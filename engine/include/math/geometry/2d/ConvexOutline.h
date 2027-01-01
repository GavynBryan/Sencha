#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <span>
#include <vector>

// Which of the points are the corners of the least convex outline round them all, anticlockwise from the leftmost. One
// between two corners is none, so points all in a line have the two at its ends.
[[nodiscard]] inline std::vector<std::size_t> ConvexOutlineOf(std::span<const Vec2d> points)
{
    std::vector<std::size_t> order(points.size());
    std::iota(order.begin(), order.end(), std::size_t{ 0 });
    std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
        return points[a].X != points[b].X ? points[a].X < points[b].X : points[a].Y < points[b].Y;
    });
    const auto same = [&](std::size_t a, std::size_t b) { return points[a] == points[b]; };
    order.erase(std::unique(order.begin(), order.end(), same), order.end());
    if (order.size() < 3)
        return order;

    std::vector<std::size_t> outline;
    const auto turnsLeft = [&](std::size_t next) {
        const Vec2d along = points[outline.back()] - points[outline[outline.size() - 2]];
        const Vec2d on = points[next] - points[outline.back()];
        return along.X * on.Y - along.Y * on.X > 0.0f;
    };
    // Along the bottom from the left, then back along the top.
    const auto addSide = [&](auto from, auto end) {
        const std::size_t start = outline.size();
        for (auto at = from; at != end; ++at)
        {
            while (outline.size() >= start + 2 && !turnsLeft(*at))
                outline.pop_back();
            outline.push_back(*at);
        }
        outline.pop_back();
    };
    addSide(order.begin(), order.end());
    addSide(order.rbegin(), order.rend());
    return outline;
}
