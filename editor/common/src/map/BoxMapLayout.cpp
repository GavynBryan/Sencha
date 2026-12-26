#include "map/BoxMapLayout.h"

#include "map/ArrowLabels.h"
#include "map/BoxColumns.h"
#include "map/RouteArrows.h"

#include <algorithm>
#include <map>
#include <utility>

namespace
{
using Metrics = MapBoxMetrics;

// The arrows that join the same two boxes, by their place in the map.
std::vector<std::vector<std::size_t>> GroupByBoxes(const BoxMap& map)
{
    std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> byBoxes;
    for (std::size_t i = 0; i < map.Arrows.size(); ++i)
        byBoxes[std::minmax({ map.Arrows[i].From, map.Arrows[i].To })].push_back(i);
    std::vector<std::vector<std::size_t>> groups;
    for (auto& [boxes, group] : byBoxes)
        groups.push_back(std::move(group));
    return groups;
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
    LaidOutBoxMap laid;
    for (const MapArrow& arrow : map.Arrows)
    {
        laid.LabelLines.push_back(WrapMapLabel(arrow.Label));
        laid.Labels.push_back(Rect2d({}, MapLabelSize(laid.LabelLines.back())));
    }
    const std::vector<std::vector<std::size_t>> groups = GroupByBoxes(map);
    std::vector<LabelStack> stacks;
    for (const std::vector<std::size_t>& group : groups)
        if (LabelStack stack = StackLabels(group, laid); !stack.Arrows.empty())
            stacks.push_back(std::move(stack));

    laid.Boxes = PlaceInColumns(map, stacks);
    for (std::size_t i = 0; i < map.Boxes.size(); ++i)
        if (map.Boxes[i].At)
            laid.Boxes[i].Position = *map.Boxes[i].At;
    laid.Arrows = RouteArrows(map, groups, laid.Boxes);
    PlaceLabels(map, stacks, laid);
    return laid;
}
