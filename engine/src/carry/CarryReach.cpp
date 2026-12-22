#include <carry/CarryReach.h>

#include <math/geometry/3d/AabbDistance.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <physics/PhysicsWorld.h>
#include <zone/ResolvedLinks.h>

namespace
{
Vec3d NearestPointOf(const BodyTransform& at, const Aabb3d& bounds, const Vec3d& from)
{
    const Vec3d local = at.Rotation.Inverse().RotateVector(from - at.Position);
    return at.Position + at.Rotation.RotateVector(NearestPointInBounds(local, bounds));
}
} // namespace

CarryReach CarryReachOf(const World& world, const PhysicsWorld& physics, const Vec3d& origin, PhysicsBodyId body)
{
    const BodyTransform at = physics.GetBodyTransform(body);
    const Aabb3d bounds = physics.GetLocalBounds(body);
    CarryReach shortest{ .Distance = (NearestPointOf(at, bounds, origin) - origin).Magnitude() };
    for (const ResolvedLink& link : ActiveLinksOf(world))
        for (const DockSide side : { DockSide::A, DockSide::B })
        {
            if (!Enters(LinkEntry::Travel, link, side))
                continue;
            const Vec3d seen = MappingFrom(link, side).TransformPoint(origin);
            const Vec3d nearest = NearestPointOf(at, bounds, seen);
            const float distance = (nearest - seen).Magnitude();
            const Transform3f& back = MappingFrom(link, OtherSide(side));
            if (distance < shortest.Distance
                && CrossApertureFromFront(*EndOf(link, side).Frame, origin, back.TransformPoint(nearest)))
                shortest = { distance, LocalCollisionKey{ link.Id, side }, back };
        }
    return shortest;
}
