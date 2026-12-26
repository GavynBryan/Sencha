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
// As often a way around is moved further out before the arrow goes straight through.
constexpr int kMostLevels = 8;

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
        Across.Boxes = boxes;
        for (const Rect2d& box : boxes)
            Upright.Boxes.push_back(Transposed(box));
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
        return IsClear(straight, arrow) ? straight : RouteAround(arrow, aside).value_or(straight);
    }

private:
    // Boxes, and what arrows took to go around them, as seen by those that go around over or under. One that
    // goes left or right does the same in a map turned on its side.
    struct Lanes
    {
        std::vector<Rect2d> Boxes;
        std::vector<Rect2d> Taken;
    };

    bool IsClear(const std::vector<Vec2d>& straight, const MapArrow& arrow) const
    {
        for (std::size_t i = 0; i < Boxes.size(); ++i)
            if (i != arrow.From && i != arrow.To && PassesThrough(Boxes[i], straight.front(), straight.back()))
                return false;
        return true;
    }

    // Over or under between boxes side by side, left or right between one over another, whichever is nearer.
    std::optional<std::vector<Vec2d>> RouteAround(const MapArrow& arrow, float aside)
    {
        const Vec2d way = Boxes[arrow.To].Center() - Boxes[arrow.From].Center();
        const bool isUpright = std::abs(way.Y) > std::abs(way.X);
        Lanes& lanes = isUpright ? Upright : Across;
        const Rect2d& from = lanes.Boxes[arrow.From];
        const Rect2d& to = lanes.Boxes[arrow.To];
        const float middle = (from.Center().Y + to.Center().Y) * 0.5f;
        std::optional<std::vector<Vec2d>> nearest;
        for (const float outwards : { -1.0f, 1.0f })
        {
            std::optional<std::vector<Vec2d>> route = RouteOnSide(lanes, from, to, outwards, aside);
            if (route && (!nearest || std::abs((*route)[1].Y - middle) < std::abs((*nearest)[1].Y - middle)))
                nearest = std::move(route);
        }
        if (!nearest)
            return std::nullopt;
        lanes.Taken.push_back(AlongLevel(*nearest));
        if (isUpright)
            std::ranges::transform(*nearest, nearest->begin(), [](Vec2d point) { return Transposed(point); });
        return nearest;
    }

    // Moved `outwards` past every box and every other arrow it would run through.
    static std::optional<std::vector<Vec2d>> RouteOnSide(const Lanes& lanes, const Rect2d& from, const Rect2d& to,
                                                         float outwards, float aside)
    {
        const auto past = [outwards](const Rect2d& box) {
            return (outwards < 0.0f ? box.Min().Y : box.Max().Y) + outwards * kFromBoxes;
        };
        const auto further = [outwards](float a, float b) { return outwards < 0.0f ? std::min(a, b) : std::max(a, b); };
        float level = further(past(from), past(to));
        for (int tried = 0; tried < kMostLevels; ++tried)
        {
            const std::vector<Vec2d> route = RouteAtLevel(from, to, level, aside);
            float clear = level;
            for (const Rect2d& box : lanes.Boxes)
            {
                // No level further out is reached by a way that is blocked already.
                if (PassesThrough(box, route[0], route[1]) || PassesThrough(box, route[2], route[3]))
                    return std::nullopt;
                if (PassesThrough(box, route[1], route[2]))
                    clear = further(clear, past(box));
            }
            if (clear == level && OverlapsAny(lanes.Taken, AlongLevel(route)))
                clear += outwards * kBetweenArrows;
            if (clear == level)
                return route;
            level = clear;
        }
        return std::nullopt;
    }

    // What no other arrow that goes around may run along.
    static Rect2d AlongLevel(const std::vector<Vec2d>& route)
    {
        const auto [left, right] = std::minmax(route[1].X, route[2].X);
        const Vec2d around(kBetweenArrows * 0.25f, kBetweenArrows * 0.25f);
        return Rect2d::FromMinMax(Vec2d(left, route[1].Y) - around, Vec2d(right, route[1].Y) + around);
    }

    const BoxMap& Map;
    const std::vector<Rect2d>& Boxes;
    std::vector<AmongAlike> Alike;
    Lanes Across;
    Lanes Upright;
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
