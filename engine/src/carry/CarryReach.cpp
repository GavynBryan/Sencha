#include <carry/CarryReach.h>

#include <controller/Aim.h>
#include <ecs/World.h>
#include <math/geometry/3d/AabbDistance.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <zone/OwnedRay.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>

namespace
{
struct PlacedBounds
{
    BodyTransform Pose{};
    Aabb3d Local{};

    float DistanceTo(const Vec3d& point) const
    {
        return DistanceToBounds(Pose.Rotation.Inverse().RotateVector(point - Pose.Position), Local);
    }
    Vec3d Middle() const { return Pose.Position + Pose.Rotation.RotateVector(Local.Center()); }
    float Radius() const { return Local.HalfExtent().Magnitude(); }
};

CarryReach ReachThrough(const ResolvedLink& link, DockSide side, const Vec3d& origin, const PlacedBounds& body)
{
    return { .Distance = body.DistanceTo(MappingFrom(link, side).TransformPoint(origin)),
             .EntryAperture = LocalCollisionKey{ link.Id, side },
             .BodyToCarrier = MappingFrom(link, OtherSide(side)).Rotation };
}

} // namespace

bool EyeMeetsBodyBy(const LocalCollisionKey& entered, const ApertureFrame& opening, const Vec3d& eye,
                    const LinkPath& eyeIsPast, const Vec3d& middle, float radius)
{
    if (!eyeIsPast.Hops().empty())
        return eyeIsPast.IsOnly(entered);
    return CrossApertureFromFront(opening, eye, middle, radius).has_value();
}

CarryReach CarryReachOf(const World& world, const PhysicsWorld& physics, const LocalCollisionSets* sets,
                        EntityId carrier, EntityId body)
{
    const Aim aim = AimOf(world, carrier);
    const PhysicsBodyId id = world.TryGet<PhysicsBodyLink>(body)->Body;
    const PlacedBounds bounds{ physics.GetBodyTransform(id), physics.GetLocalBounds(id) };
    const CarryReach straight{ .Distance = bounds.DistanceTo(aim.Origin) };
    const std::span<const ResolvedLink> links = ActiveLinksOf(world);
    if (links.empty())
        return straight;

    const RayStart look = RayStartFromOwner(world, carrier, aim.Origin, aim.Direction, sets);
    const auto meetsTheBodyBy = [&](const ResolvedLink& link, DockSide side) {
        const Vec3d middleAsSeen = MappingFrom(link, OtherSide(side)).TransformPoint(bounds.Middle());
        return EyeMeetsBodyBy({ link.Id, side }, *EndOf(link, side).Frame, aim.Origin, look.Past, middleAsSeen,
                              bounds.Radius());
    };
    CarryReach shortest = straight;
    float farthest = straight.Distance;
    for (const ResolvedLink& link : links)
        for (const DockSide side : { DockSide::A, DockSide::B })
        {
            if (!Enters(LinkEntry::Travel, link, side))
                continue;
            const CarryReach reach = ReachThrough(link, side, aim.Origin, bounds);
            farthest = std::max(farthest, reach.Distance);
            if (reach.Distance < shortest.Distance && meetsTheBodyBy(link, side))
                shortest = reach;
        }

    // Distances are to the nearest side; the aim may meet the body as much as its diagonal further.
    const float rayLength = farthest + 2.0f * bounds.Radius();
    const std::array<EntityId, 1> ignored{ carrier };
    const LinkedRaycastHit aimed = RaycastThroughLinks(PhysicsQueries(physics), links, sets, look.Origin, look.Direction,
                                                       rayLength, { .IgnoreEntities = ignored });
    if (!aimed.Hit.Hit || aimed.Hit.Entity != body)
        return shortest;
    LinkPath toBody = look.Past;
    if (aimed.Through)
        (void)toBody.Append(LocalCollisionKey{ aimed.Through->Id, aimed.Through->Entered });
    (void)toBody.Append(aimed.Hit.SticksOutOf);
    const std::span<const LocalCollisionKey> entered = toBody.Hops();
    if (entered.empty())
        return straight;
    if (entered.size() > 1)
        return shortest;
    return ReachThrough(*world.GetResource<ResolvedLinks>().Find(entered[0].Link), entered[0].Side, aim.Origin, bounds);
}
