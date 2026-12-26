#include "map/BoxMapHit.h"

#include <math/geometry/Segment.h>

#include <algorithm>

namespace
{
bool IsWithinReach(Vec2d a, Vec2d b, float reach)
{
    return (a - b).SqrMagnitude() <= reach * reach;
}

bool PassesNear(const std::vector<Vec2d>& route, Vec2d point, float reach)
{
    for (std::size_t i = 1; i < route.size(); ++i)
        if (SqrDistanceToSegment(point, route[i - 1], route[i]) <= reach * reach)
            return true;
    return false;
}

std::optional<MapHit> HitOutlet(const BoxMap& map, const LaidOutBoxMap& laid, Vec2d point, float reach)
{
    for (std::size_t i = map.Boxes.size(); i-- > 0;)
    {
        const MapBox& box = map.Boxes[i];
        for (std::size_t outlet = 0; outlet < box.Outlets.size(); ++outlet)
            if (IsWithinReach(MapOutletPoint(box, laid.Boxes[i], outlet), point, reach))
                return MapHit{ MapPart::Outlet, i, outlet };
        if (box.StartsArrows && IsWithinReach(MapOutletPoint(box, laid.Boxes[i], std::nullopt), point, reach))
            return MapHit{ MapPart::Outlet, i, std::nullopt };
    }
    return std::nullopt;
}

// The last arrow `isHit` says yes to, a selected one before any other: where several meet, the one in hand.
template <typename IsHit>
std::optional<std::size_t> LastArrow(const BoxMap& map, IsHit&& isHit)
{
    std::optional<std::size_t> found;
    for (std::size_t i = map.Arrows.size(); i-- > 0;)
    {
        if ((found && !map.Arrows[i].Selected) || !isHit(i))
            continue;
        found = i;
        if (map.Arrows[i].Selected)
            break;
    }
    return found;
}
} // namespace

std::optional<std::size_t> MapBoxAt(const LaidOutBoxMap& laid, Vec2d point)
{
    // The last is drawn over the others.
    for (std::size_t i = laid.Boxes.size(); i-- > 0;)
        if (laid.Boxes[i].Contains(point))
            return i;
    return std::nullopt;
}

MapHit HitBoxMap(const BoxMap& map, const LaidOutBoxMap& laid, Vec2d point, const MapReach& reach)
{
    const float near = reach.Near;
    if (const std::optional<MapHit> outlet = HitOutlet(map, laid, point, near))
        return *outlet;
    if (const auto arrow = LastArrow(map, [&](std::size_t i) { return IsWithinReach(laid.Arrows[i].back(), point, near); }))
        return { MapPart::ArrowEnd, *arrow };
    // Before a label, which can lie over a box where there was no clear place for it.
    if (const std::optional<std::size_t> box = MapBoxAt(laid, point))
        return { MapPart::Box, *box };
    const auto isOnLabel = [&](std::size_t i) { return !map.Arrows[i].Label.empty() && laid.Labels[i].Contains(point); };
    if (const auto arrow = reach.Labels ? LastArrow(map, isOnLabel) : std::nullopt)
        return { MapPart::Arrow, *arrow };
    if (const auto arrow = LastArrow(map, [&](std::size_t i) { return PassesNear(laid.Arrows[i], point, near); }))
        return { MapPart::Arrow, *arrow };
    return {};
}
