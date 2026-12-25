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
} // namespace

std::optional<std::size_t> MapBoxAt(const LaidOutBoxMap& laid, Vec2d point)
{
    // The last is drawn over the others.
    for (std::size_t i = laid.Boxes.size(); i-- > 0;)
        if (laid.Boxes[i].Contains(point))
            return i;
    return std::nullopt;
}

MapHit HitBoxMap(const BoxMap& map, const LaidOutBoxMap& laid, Vec2d point, float reach)
{
    if (const std::optional<MapHit> outlet = HitOutlet(map, laid, point, reach))
        return *outlet;
    for (std::size_t i = laid.Arrows.size(); i-- > 0;)
        if (IsWithinReach(laid.Arrows[i].back(), point, reach))
            return { MapPart::ArrowEnd, i };
    if (const std::optional<std::size_t> box = MapBoxAt(laid, point))
        return { MapPart::Box, *box };
    for (std::size_t i = laid.Arrows.size(); i-- > 0;)
        if (PassesNear(laid.Arrows[i], point, reach))
            return { MapPart::Arrow, i };
    return {};
}
