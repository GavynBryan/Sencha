#include <zone/OwnedRay.h>

#include <ecs/World.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossingAdmission.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>

#include <optional>

namespace
{
    // The pose AimOf measures an aim from.
    std::optional<Vec3d> MiddleOf(const World& world, EntityId entity)
    {
        if (const WorldTransform* placed = world.TryGetIfRegistered<WorldTransform>(entity))
            return placed->Value.Position;
        const LocalTransform* local = world.TryGetIfRegistered<LocalTransform>(entity);
        return local != nullptr ? std::optional(local->Value.Position) : std::nullopt;
    }

    // What hangs from something that moves goes through a link when that does. What nothing moves is where it was placed.
    EntityId WhoseSideCounts(const World& world, EntityId owner)
    {
        return StandsStill(world, owner) ? owner : PresentationRootOf(world, owner);
    }

    // An end that lets nobody in is still open behind whoever has just come out of it.
    std::optional<LinkContinuation> FirstOpeningBetween(const World& world, EntityId owner, const LocalCollisionSets* sets,
                                                        const Vec3d& from, const Vec3d& to)
    {
        const RecentLinkExits* exits = world.TryGetResource<RecentLinkExits>();
        const auto isOpen = [&](const ResolvedLinkEnd& end) {
            const bool letsOwnerIn = Enters(LinkEntry::Travel, *end.Link, end.Side)
                || (exits != nullptr && ExitInPhysics(*end.Link, end.Side) && exits->CameOutOf(owner, end.Id, end.Side));
            return letsOwnerIn && (sets == nullptr || sets->Find({ end.Id, end.Side }).has_value());
        };
        const std::optional<LinkEndCrossing> first =
            FirstApertureCrossing(ActiveLinksOf(world), {}, from, to, ApertureTolerance::RectangleEdge, isOpen);
        return first ? std::optional(ContinuationPast(*first, to)) : std::nullopt;
    }

    LinkPassage PassageAtStart(const World& world, const LocalCollisionKey& entered, const RayStart& start)
    {
        const ResolvedLink& link = *world.GetResource<ResolvedLinks>().Find(entered.Link);
        return { .Id = link.Id,
                 .Link = link.Link,
                 .Entered = entered.Side,
                 .Mapping = MappingFrom(link, entered.Side),
                 .Exit = start.Origin,
                 .ExitDirection = start.Direction };
    }
}

RayStart RayStartFromOwner(const World& world, EntityId owner, const Vec3d& origin, const Vec3d& direction,
                           const LocalCollisionSets* sets)
{
    RayStart start{ .Origin = origin, .Direction = direction, .Frame = GravityFrameOf(world, owner) };
    if (ActiveLinksOf(world).empty() || !world.IsAlive(owner))
        return start;
    const std::optional<Vec3d> held = MiddleOf(world, owner);
    if (!held || (origin - *held).SqrMagnitude() > kOwnersReach * kOwnersReach)
        return start;

    const EntityId mover = WhoseSideCounts(world, owner);
    Vec3d from = MiddleOf(world, mover).value_or(*held);
    while (const std::optional<LinkContinuation> past = FirstOpeningBetween(world, mover, sets, from, start.Origin))
    {
        if (!start.Past.Append(LocalCollisionKey{ past->Link->Id, past->Entered }))
            break;
        from = past->Exit;
        start.Origin = past->End;
        start.Direction = past->Mapping.Rotation.RotateVector(start.Direction);
        start.Frame = GravityFramePast(*past->Link, past->Entered, start.Frame);
    }
    return start;
}

LinkedRaycastHit RaycastFromOwner(const World& world, EntityId owner, const PhysicsQueries& queries,
                                  const LocalCollisionSets* sets, const Vec3d& origin, const Vec3d& unitDirection,
                                  float maxDistance, const PhysicsQueryFilter& filter)
{
    const RayStart start = RayStartFromOwner(world, owner, origin, unitDirection, sets);
    LinkedRaycastHit ray = RaycastThroughLinks(queries, ActiveLinksOf(world), sets, start.Origin, start.Direction,
                                               maxDistance, filter);
    if (start.Past.Hops().empty())
        return ray;
    LinkPath toHit = start.Past;
    if (ray.Through)
        (void)toHit.Append(LocalCollisionKey{ ray.Through->Id, ray.Through->Entered });
    const std::span<const LocalCollisionKey> hops = toHit.Hops();
    if (hops.empty())
        ray.Through.reset();
    else if (!ray.Through || hops.size() < start.Past.Hops().size())
        ray.Through = PassageAtStart(world, hops.back(), start);
    return ray;
}
