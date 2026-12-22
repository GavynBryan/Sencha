#include <spatial/acoustic/AcousticZone.h>

#include <limits>

std::uint32_t FindAcousticNode(const AcousticZone& zone, const Vec3d& position)
{
    const AcousticCell cell = zone.Cells.Find(position).Cell;
    if (cell.Kind() == AcousticCellKind::Clear)
        return cell.Value();
    if (cell.Kind() == AcousticCellKind::Closed)
        return kNoAcousticNode;

    std::uint32_t node = kNoAcousticNode;
    float nearest = std::numeric_limits<float>::max();
    zone.Cells.VisitAirNear(position, [&](const AcousticAirPoint& point)
    {
        const float distance = Vec3d::SqrDistance(position, point.Position);
        if (distance >= nearest || zone.Surfaces.SegmentOccluded(position, point.Position))
            return;
        nearest = distance;
        node = point.Node;
    });
    return node;
}
