#include <spatial/acoustic/AcousticZone.h>

#include <limits>

namespace
{
template <typename Accept>
AcousticAirPoint NearestAirThat(const AcousticZone& zone, const Vec3d& position, float within, const Accept& accept)
{
    AcousticAirPoint found;
    float nearest = within * within;
    VisitAirNear(zone, position, [&](const AcousticAirPoint& point)
    {
        const float distance = Vec3d::SqrDistance(position, point.Position);
        if (distance >= nearest || !accept(point))
            return;
        nearest = distance;
        found = point;
    });
    return found;
}
} // namespace

AcousticAirPoint FindNearestAir(const AcousticZone& zone, const Vec3d& position)
{
    return NearestAirThat(zone, position, 1.0f, [](const AcousticAirPoint&) { return true; });
}

std::uint32_t FindAcousticNode(const AcousticZone& zone, const Vec3d& position)
{
    const AcousticCell cell = zone.Cells.Find(position).Cell;
    if (cell.Kind() == AcousticCellKind::Clear)
        return cell.Value();
    if (cell.Kind() == AcousticCellKind::Closed)
        return kNoAcousticNode;

    return NearestAirThat(zone, position, std::numeric_limits<float>::infinity(), [&](const AcousticAirPoint& point)
                          { return !zone.Surfaces.AirSegmentOccluded(position, point.Position); })
        .Node;
}
