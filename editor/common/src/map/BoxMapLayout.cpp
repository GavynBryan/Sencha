#include "map/BoxMapLayout.h"

#include "map/ArrowRoute.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>

namespace
{
constexpr float kBetweenRanks = 90.0f;
constexpr float kBetweenBoxes = 30.0f;
constexpr float kBetweenGroups = 60.0f;
// Between arrows that join the same two boxes.
constexpr float kBetweenArrows = 16.0f;

using Metrics = MapBoxMetrics;

float UpToGrid(float length)
{
    return std::ceil(length / Metrics::kGrid) * Metrics::kGrid;
}

Vec2d SizeOf(const MapBox& box)
{
    const float rows = Metrics::kTitle + Metrics::kNote * static_cast<float>(box.Notes.size())
        + Metrics::kOutlet * static_cast<float>(box.Outlets.size());
    return { box.Width, UpToGrid(rows + Metrics::kPadding) };
}

// Boxes in columns: one the arrows lead to is a column after the first that leads to it. A box
// nothing before it leads to begins a group of its own, below. Where a box was put by hand
// changes nothing here, so putting one moves no other.
class ColumnPlacing
{
public:
    explicit ColumnPlacing(const BoxMap& map)
        : Next(map.Boxes.size())
        , Placed(map.Boxes.size(), false)
    {
        for (const MapArrow& arrow : map.Arrows)
            Next[arrow.From].push_back(arrow.To);
        for (const MapBox& box : map.Boxes)
            Sizes.push_back(SizeOf(box));
    }

    std::vector<Rect2d> Place()
    {
        std::vector<Rect2d> places(Sizes.size());
        float top = 0.0f;
        for (std::size_t first = 0; first < Sizes.size(); ++first)
            if (!Placed[first])
                top = PlaceGroup(first, top, places) + kBetweenGroups;
        return places;
    }

private:
    // Returns how far down it reaches.
    float PlaceGroup(std::size_t first, float top, std::vector<Rect2d>& places)
    {
        float left = 0.0f;
        float bottom = top;
        Placed[first] = true;
        for (std::vector<std::size_t> column = { first }; !column.empty(); column = After(column))
        {
            float width = 0.0f;
            float y = top;
            for (const std::size_t box : column)
            {
                places[box] = Rect2d({ left, y }, Sizes[box]);
                y += Sizes[box].Y + kBetweenBoxes;
                width = std::max(width, Sizes[box].X);
            }
            bottom = std::max(bottom, y - kBetweenBoxes);
            left += UpToGrid(width) + kBetweenRanks;
        }
        return bottom;
    }

    std::vector<std::size_t> After(const std::vector<std::size_t>& column)
    {
        std::vector<std::size_t> after;
        for (const std::size_t box : column)
            for (const std::size_t next : Next[box])
            {
                if (Placed[next])
                    continue;
                Placed[next] = true;
                after.push_back(next);
            }
        return after;
    }

    std::vector<std::vector<std::size_t>> Next;
    std::vector<Vec2d> Sizes;
    std::vector<bool> Placed;
};

// The arrows between two boxes side by side, each way counted from the same side.
std::vector<float> SideSteps(const BoxMap& map)
{
    const auto pairOf = [](const MapArrow& arrow) { return std::minmax({ arrow.From, arrow.To }); };
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> together;
    for (const MapArrow& arrow : map.Arrows)
        if (!arrow.Outlet)
            ++together[pairOf(arrow)];
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> passed;
    std::vector<float> steps;
    for (const MapArrow& arrow : map.Arrows)
    {
        if (arrow.Outlet)
        {
            steps.push_back(0.0f);
            continue;
        }
        const auto pair = pairOf(arrow);
        const float place = static_cast<float>(passed[pair]++) - static_cast<float>(together[pair] - 1) * 0.5f;
        steps.push_back((arrow.From <= arrow.To ? place : -place) * kBetweenArrows);
    }
    return steps;
}
} // namespace

Rect2d LaidOutBoxMap::Bounds() const
{
    if (Boxes.empty())
        return {};
    Vec2d low = Boxes.front().Min();
    Vec2d high = Boxes.front().Max();
    for (const Rect2d& box : Boxes)
    {
        low = { std::min(low.X, box.Min().X), std::min(low.Y, box.Min().Y) };
        high = { std::max(high.X, box.Max().X), std::max(high.Y, box.Max().Y) };
    }
    return Rect2d::FromMinMax(low, high);
}

Vec2d MapOutletPoint(const MapBox& box, const Rect2d& at, std::optional<std::size_t> outlet)
{
    float down = Metrics::kTitle * 0.5f;
    if (outlet)
        down = Metrics::kTitle + Metrics::kNote * static_cast<float>(box.Notes.size())
            + Metrics::kOutlet * (static_cast<float>(*outlet) + 0.5f);
    return { at.Max().X, at.Min().Y + down };
}

LaidOutBoxMap LayOutBoxMap(const BoxMap& map)
{
    LaidOutBoxMap laid{ .Boxes = ColumnPlacing(map).Place(), .Arrows = {} };
    for (std::size_t i = 0; i < map.Boxes.size(); ++i)
        if (map.Boxes[i].At)
            laid.Boxes[i].Position = *map.Boxes[i].At;
    const std::vector<float> steps = SideSteps(map);
    for (std::size_t i = 0; i < map.Arrows.size(); ++i)
    {
        const MapArrow& arrow = map.Arrows[i];
        const Rect2d& from = laid.Boxes[arrow.From];
        const Rect2d& to = laid.Boxes[arrow.To];
        if (arrow.Outlet)
            laid.Arrows.push_back(RouteToBox(MapOutletPoint(map.Boxes[arrow.From], from, arrow.Outlet), to));
        else if (arrow.From == arrow.To)
            laid.Arrows.push_back(RouteBackToBox(from, steps[i]));
        else
            laid.Arrows.push_back(RouteBetweenBoxes(from, to, steps[i]));
    }
    return laid;
}
