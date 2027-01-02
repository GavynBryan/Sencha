#include <zone/LinkedAppearance.h>

#include <math/geometry/3d/RigidMapping.h>

#include <optional>

Vec3d WherePlaceAppears(std::span<const ResolvedLink> links, const Vec3d& from, const Vec3d& place)
{
    Vec3d nearest = place;
    for (const ResolvedLink& link : links)
        for (const DockSide side : { DockSide::A, DockSide::B })
        {
            const Vec3d image = InverseRigidMapping(MappingFrom(link, side)).TransformPoint(place);
            if ((image - from).SqrMagnitude() >= (nearest - from).SqrMagnitude())
                continue;
            const std::optional<LinkContinuation> way = ContinueThroughLinks(links, from, image, LinkEntry::Sight);
            if (way && way->Link == &link && way->Entered == side)
                nearest = image;
        }
    return nearest;
}
