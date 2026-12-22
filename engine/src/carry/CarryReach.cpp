#include <carry/CarryReach.h>

#include <controller/Aim.h>
#include <ecs/World.h>
#include <math/geometry/3d/AabbDistance.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>

namespace
{
struct PlacedBounds
{
    BodyTransform At{};
    Aabb3d Bounds{};

    Vec3d NearestTo(const Vec3d& from) const
    {
        const Vec3d local = At.Rotation.Inverse().RotateVector(from - At.Position);
        return At.Position + At.Rotation.RotateVector(NearestPointInBounds(local, Bounds));
    }
};

CarryReach ReachInBy(const ResolvedLink& link, DockSide side, const Vec3d& origin, const PlacedBounds& body)
{
    const Vec3d past = MappingFrom(link, side).TransformPoint(origin);
    return { .Distance = (body.NearestTo(past) - past).Magnitude(),
             .Through = LocalCollisionKey{ link.Id, side },
             .Back = MappingFrom(link, OtherSide(side)) };
}

bool LinePassesFromFront(const ResolvedLink& link, DockSide side, const Vec3d& origin, const PlacedBounds& body)
{
    const Vec3d nearest = body.NearestTo(MappingFrom(link, side).TransformPoint(origin));
    return CrossApertureFromFront(*EndOf(link, side).Frame, origin,
                                  MappingFrom(link, OtherSide(side)).TransformPoint(nearest))
        .has_value();
}
} // namespace

CarryReach CarryReachOf(const World& world, const PhysicsWorld& physics, const LocalCollisionSets* sets,
                        EntityId carrier, EntityId body)
{
    const Aim aim = AimOf(world, carrier);
    const PhysicsBodyId id = world.TryGet<PhysicsBodyLink>(body)->Body;
    const PlacedBounds placed{ physics.GetBodyTransform(id), physics.GetLocalBounds(id) };
    const CarryReach straight{ .Distance = (placed.NearestTo(aim.Origin) - aim.Origin).Magnitude() };
    const std::span<const ResolvedLink> links = ActiveLinksOf(world);
    if (links.empty())
        return straight;

    CarryReach shortest = straight;
    float farthest = straight.Distance;
    for (const ResolvedLink& link : links)
        for (const DockSide side : { DockSide::A, DockSide::B })
        {
            if (!Enters(LinkEntry::Travel, link, side))
                continue;
            const CarryReach reach = ReachInBy(link, side, aim.Origin, placed);
            farthest = std::max(farthest, reach.Distance);
            if (reach.Distance < shortest.Distance && LinePassesFromFront(link, side, aim.Origin, placed))
                shortest = reach;
        }

    const std::array<EntityId, 1> ignored{ carrier };
    const LinkedRaycastHit seen =
        RaycastThroughLinks(PhysicsQueries(physics), links, sets, aim.Origin, aim.Direction,
                            farthest + 2.0f * placed.Bounds.HalfExtent().Magnitude(), { .IgnoreEntities = ignored });
    if (!seen.Hit.Hit || seen.Hit.Entity != body)
        return shortest;
    if (!seen.Through)
        return straight;
    return ReachInBy(*world.GetResource<ResolvedLinks>().Find(seen.Through->Id), seen.Through->Entered, aim.Origin,
                     placed);
}
