#include "map/RouteArrows.h"

#include "map/ArrowRoute.h"
#include "map/BoxMapLayout.h"

#include <algorithm>
#include <cmath>

namespace
{
// Between arrows that join the same two boxes, and between those that go around others.
constexpr float kBetweenArrows = 16.0f;
// Between arrows that go around their own box.
constexpr float kBetweenRounds = 6.0f;
// Between an arrow that goes around boxes and the nearest of them.
constexpr float kFromBoxes = 22.0f;
// As many arrows go around the same side of the same boxes; one more goes straight through.
constexpr int kMostAround = 4;

// Which of the arrows that join the same two boxes one is.
struct AmongAlike
{
    std::size_t Place = 0;
    std::size_t Count = 1;
};

// How far along `room` it goes, all of them as far apart as fits.
float PlaceAlong(float room, const AmongAlike& one)
{
    if (one.Count < 2)
        return 0.0f;
    return static_cast<float>(one.Place) * std::min(kBetweenArrows, room / static_cast<float>(one.Count - 1));
}

Vec2d Transposed(Vec2d point)
{
    return { point.Y, point.X };
}

Rect2d Transposed(const Rect2d& box)
{
    return { Transposed(box.Position), Transposed(box.Size) };
}

// One that only runs along an edge does not.
bool PassesThrough(const Rect2d& box, Vec2d from, Vec2d to)
{
    float enters = 0.0f;
    float leaves = 1.0f;
    const auto clip = [&](float start, float step, float low, float high) {
        if (step == 0.0f)
            return start > low && start < high;
        const float a = (low - start) / step;
        const float b = (high - start) / step;
        enters = std::max(enters, std::min(a, b));
        leaves = std::min(leaves, std::max(a, b));
        return enters < leaves;
    };
    return clip(from.X, to.X - from.X, box.Min().X, box.Max().X)
        && clip(from.Y, to.Y - from.Y, box.Min().Y, box.Max().Y);
}

class ArrowRouting
{
public:
    ArrowRouting(const BoxMap& map, const std::vector<std::vector<std::size_t>>& groups, const std::vector<Rect2d>& boxes)
        : Map(map)
        , Boxes(boxes)
        , Alike(map.Arrows.size())
    {
        for (const std::vector<std::size_t>& group : groups)
        {
            // One from an outlet is kept apart by that.
            std::vector<std::size_t> counted = group;
            std::erase_if(counted, [&](std::size_t arrow) { return map.Arrows[arrow].Outlet.has_value(); });
            for (std::size_t place = 0; place < counted.size(); ++place)
                Alike[counted[place]] = { .Place = place, .Count = counted.size() };
        }
    }

    std::vector<Vec2d> Route(std::size_t index)
    {
        const MapArrow& arrow = Map.Arrows[index];
        const AmongAlike& alike = Alike[index];
        const Rect2d& from = Boxes[arrow.From];
        const Rect2d& to = Boxes[arrow.To];
        if (arrow.Outlet)
        {
            const Vec2d start = MapOutletPoint(Map.Boxes[arrow.From], from, arrow.Outlet);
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
        std::vector<Vec2d> straight = RouteBetweenBoxes(from, to, arrow.From < arrow.To ? aside : -aside);
        const std::vector<std::size_t> between = BoxesOn(straight, arrow);
        return between.empty() ? straight : RouteAround(arrow, between, aside).value_or(straight);
    }

private:
    std::vector<std::size_t> BoxesOn(const std::vector<Vec2d>& straight, const MapArrow& arrow) const
    {
        std::vector<std::size_t> on;
        for (std::size_t i = 0; i < Boxes.size(); ++i)
            if (i != arrow.From && i != arrow.To && PassesThrough(Boxes[i], straight.front(), straight.back()))
                on.push_back(i);
        return on;
    }

    bool IsClear(const std::vector<Vec2d>& route) const
    {
        return std::ranges::none_of(Boxes, [&](const Rect2d& box) {
            for (std::size_t piece = 1; piece < route.size(); ++piece)
                if (PassesThrough(box, route[piece - 1], route[piece]))
                    return true;
            return false;
        });
    }

    // Over or under what lies between boxes side by side, left or right of it between one over another,
    // as near as it is clear of every box and of the arrows that went around before it.
    std::optional<std::vector<Vec2d>> RouteAround(const MapArrow& arrow, const std::vector<std::size_t>& between, float aside)
    {
        const Vec2d way = Boxes[arrow.To].Center() - Boxes[arrow.From].Center();
        const bool isUpright = std::abs(way.Y) > std::abs(way.X);
        const auto turned = [&](std::size_t box) { return isUpright ? Transposed(Boxes[box]) : Boxes[box]; };
        const Rect2d from = turned(arrow.From);
        const Rect2d to = turned(arrow.To);
        float low = std::min(from.Min().Y, to.Min().Y);
        float high = std::max(from.Max().Y, to.Max().Y);
        for (const std::size_t box : between)
        {
            low = std::min(low, turned(box).Min().Y);
            high = std::max(high, turned(box).Max().Y);
        }
        for (int before = 0; before < kMostAround; ++before)
        {
            const float away = kFromBoxes + static_cast<float>(before) * kBetweenArrows;
            for (const float level : { low - away, high + away })
            {
                std::vector<Vec2d> route = RouteAtLevel(from, to, level, aside);
                if (isUpright)
                    std::ranges::transform(route, route.begin(), [](Vec2d point) { return Transposed(point); });
                const Rect2d along = AlongLevel(route[1], route[2]);
                if (OverlapsAny(Levels, along) || !IsClear(route))
                    continue;
                Levels.push_back(along);
                return route;
            }
        }
        return std::nullopt;
    }

    // What no other arrow that goes around may run along.
    static Rect2d AlongLevel(Vec2d start, Vec2d end)
    {
        const Vec2d around(kBetweenArrows * 0.25f, kBetweenArrows * 0.25f);
        const Vec2d low(std::min(start.X, end.X), std::min(start.Y, end.Y));
        const Vec2d high(std::max(start.X, end.X), std::max(start.Y, end.Y));
        return Rect2d::FromMinMax(low - around, high + around);
    }

    const BoxMap& Map;
    const std::vector<Rect2d>& Boxes;
    std::vector<AmongAlike> Alike;
    std::vector<Rect2d> Levels;
};
} // namespace

std::vector<std::vector<Vec2d>> RouteArrows(const BoxMap& map, const std::vector<std::vector<std::size_t>>& groups,
                                            const std::vector<Rect2d>& boxes)
{
    ArrowRouting routing(map, groups, boxes);
    std::vector<std::vector<Vec2d>> routes;
    for (std::size_t i = 0; i < map.Arrows.size(); ++i)
        routes.push_back(routing.Route(i));
    return routes;
}
