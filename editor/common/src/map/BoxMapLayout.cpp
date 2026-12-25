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
// Between arrows that go around their own box.
constexpr float kBetweenRounds = 6.0f;

constexpr float kMostLabelWidth = 160.0f;
// Of an ordinary letter, and no less: the text is measured only when it is drawn.
constexpr float kLetterWidth = 7.0f;
// Nearer the box an arrow leaves than the one it reaches, where several often meet.
constexpr float kLabelAlong = 0.4f;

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

float LabelWidth(const MapArrow& arrow)
{
    return std::min(static_cast<float>(arrow.Label.size()) * kLetterWidth, kMostLabelWidth) + 2.0f * Metrics::kPadding;
}

// Boxes in columns: one the arrows lead to is a column after the first that leads to it. A box
// nothing before it leads to begins a group of its own, below. Where a box was put by hand
// changes nothing here, so putting one moves no other.
class ColumnPlacing
{
public:
    explicit ColumnPlacing(const BoxMap& map)
        : Arrows(map.Arrows)
        , Next(map.Boxes.size())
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
        for (std::vector<std::size_t> column = { first }; !column.empty();)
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
            std::vector<std::size_t> after = After(column);
            left += UpToGrid(width) + RoomBetween(column, after);
            column = std::move(after);
        }
        return bottom;
    }

    // Enough for the widest label of an arrow between the two columns to lie clear of both.
    float RoomBetween(const std::vector<std::size_t>& column, const std::vector<std::size_t>& after) const
    {
        const auto holds = [](const std::vector<std::size_t>& boxes, std::size_t box) {
            return std::ranges::find(boxes, box) != boxes.end();
        };
        float room = kBetweenRanks;
        for (const MapArrow& arrow : Arrows)
            if (!arrow.Label.empty() && ((holds(column, arrow.From) && holds(after, arrow.To))
                                         || (holds(after, arrow.From) && holds(column, arrow.To))))
                room = std::max(room, UpToGrid((LabelWidth(arrow) * 0.5f + Metrics::kPadding) / kLabelAlong));
        return room;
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

    const std::vector<MapArrow>& Arrows;
    std::vector<std::vector<std::size_t>> Next;
    std::vector<Vec2d> Sizes;
    std::vector<bool> Placed;
};

// Which of the arrows that join the same two boxes one is.
struct AmongAlike
{
    std::size_t Place = 0;
    std::size_t Count = 1;
};

// By their place in the map. One from an outlet is alone: its outlet keeps it apart.
std::vector<AmongAlike> CountAlike(const BoxMap& map)
{
    const auto pairOf = [](const MapArrow& arrow) { return std::minmax({ arrow.From, arrow.To }); };
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> together;
    std::vector<AmongAlike> alike(map.Arrows.size());
    for (std::size_t i = 0; i < map.Arrows.size(); ++i)
        if (!map.Arrows[i].Outlet)
            alike[i].Place = together[pairOf(map.Arrows[i])]++;
    for (std::size_t i = 0; i < map.Arrows.size(); ++i)
        if (!map.Arrows[i].Outlet)
            alike[i].Count = together[pairOf(map.Arrows[i])];
    return alike;
}

// How far along `room` it goes, all of them as far apart as fits.
float PlaceAlong(float room, const AmongAlike& one)
{
    if (one.Count < 2)
        return 0.0f;
    return static_cast<float>(one.Place) * std::min(kBetweenArrows, room / static_cast<float>(one.Count - 1));
}

std::vector<Vec2d> RouteOf(const MapArrow& arrow, const AmongAlike& alike, const BoxMap& map,
                           const std::vector<Rect2d>& places)
{
    const Rect2d& from = places[arrow.From];
    const Rect2d& to = places[arrow.To];
    if (arrow.Outlet)
    {
        const Vec2d start = MapOutletPoint(map.Boxes[arrow.From], from, arrow.Outlet);
        return arrow.From == arrow.To ? RouteAroundBox(start, to, static_cast<float>(*arrow.Outlet) * kBetweenRounds)
                                      : RouteToBox(start, to);
    }
    // Of two boxes in the same place there is only one to lead back to.
    if (arrow.From == arrow.To || (to.Center() - from.Center()).Magnitude() <= 0.0f)
        return RouteBackToBox(from, PlaceAlong(RoomOnTopOfBox(from), alike));
    const float room = 2.0f * RoomBetweenBoxes(from, to);
    const AmongAlike last{ .Place = alike.Count - 1, .Count = alike.Count };
    const float aside = PlaceAlong(room, alike) - PlaceAlong(room, last) * 0.5f;
    // Each way is counted from the same side.
    return RouteBetweenBoxes(from, to, arrow.From < arrow.To ? aside : -aside);
}

Rect2d LabelOf(const MapArrow& arrow, const std::vector<Vec2d>& route)
{
    return Rect2d::FromCenterSize(PointAlongRoute(route, kLabelAlong), { LabelWidth(arrow), Metrics::kNote });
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
    LaidOutBoxMap laid{ .Boxes = ColumnPlacing(map).Place(), .Arrows = {}, .Labels = {} };
    for (std::size_t i = 0; i < map.Boxes.size(); ++i)
        if (map.Boxes[i].At)
            laid.Boxes[i].Position = *map.Boxes[i].At;
    const std::vector<AmongAlike> alike = CountAlike(map);
    for (std::size_t i = 0; i < map.Arrows.size(); ++i)
    {
        laid.Arrows.push_back(RouteOf(map.Arrows[i], alike[i], map, laid.Boxes));
        laid.Labels.push_back(LabelOf(map.Arrows[i], laid.Arrows.back()));
    }
    return laid;
}
