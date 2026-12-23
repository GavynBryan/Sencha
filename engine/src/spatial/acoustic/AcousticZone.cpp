#include <spatial/acoustic/AcousticZone.h>

#include <limits>

AcousticAirPoint FindAcousticAir(const AcousticZone& zone, const Vec3d& position)
{
    const AcousticCell cell = zone.Cells.Find(position).Cell;
    if (cell.Kind() == AcousticCellKind::Clear)
        return { position, cell.Value() };
    AcousticAirPoint seen{ position, kNoAcousticNode };
    if (cell.Kind() == AcousticCellKind::Closed)
        return seen;

    float nearest = std::numeric_limits<float>::max();
    VisitAirNear(zone, position, [&](const AcousticAirPoint& point)
    {
        const float distance = Vec3d::SqrDistance(position, point.Position);
        if (distance >= nearest || zone.Surfaces.AirSegmentOccluded(position, point.Position))
            return;
        nearest = distance;
        seen = point;
    });
    return seen;
}
