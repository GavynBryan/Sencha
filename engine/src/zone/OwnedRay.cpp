#include <zone/OwnedRay.h>

#include <ecs/World.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossingAdmission.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>

#include <cstddef>
#include <optional>
#include <span>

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

    // Whose crossing takes `owner` through a link: the root it hangs from, where something moves it. What nothing moves
    // is where it was placed, whatever it hangs from.
    EntityId WhoCrossesWith(const World& world, EntityId owner)
    {
        const bool isMoved = !StandsStill(world, owner);
        return isMoved ? PresentationRootOf(world, owner) : owner;
    }

    const ResolvedLink& LinkEntered(const World& world, const LocalCollisionKey& opening)
    {
        return *world.GetResource<ResolvedLinks>().Find(opening.Link);
    }

    std::optional<LinkContinuation> FirstOpeningBetween(const World& world, EntityId crosser,
                                                        const LocalCollisionSets* sets, const Vec3d& from,
                                                        const Vec3d& to)
    {
        const RecentLinkExits* exits = world.TryGetResource<RecentLinkExits>();
        const auto isOpen = [&](const ResolvedLinkEnd& end) {
            return IsOpenTo(*end.Link, end.Side, crosser, LinkEntry::Travel, exits)
                && (sets == nullptr || sets->Find({ end.Id, end.Side }).has_value());
        };
        const std::optional<LinkEndCrossing> first =
            FirstApertureCrossing(ActiveLinksOf(world), {}, from, to, ApertureTolerance::RectangleEdge, isOpen);
        return first ? std::optional(ContinuationPast(*first, to)) : std::nullopt;
    }

    // Says of `passage` that it is by `opening`, and leaves where the ray was then.
    void NameOpening(LinkPassage& passage, const World& world, const LocalCollisionKey& opening)
    {
        const ResolvedLink& link = LinkEntered(world, opening);
        passage.Id = link.Id;
        passage.Link = link.Link;
        passage.Entered = opening.Side;
        passage.Mapping = MappingFrom(link, opening.Side);
    }

    // `met` is the opening the ray went through after it started, if it did.
    std::optional<LinkPassage> LastOpeningBeforeHit(const World& world, const RayStart& start,
                                                    const std::optional<LinkPassage>& met)
    {
        const std::span<const LocalCollisionKey> past = start.Past.Hops();
        if (past.empty())
            return met;
        if (!met)
        {
            LinkPassage startedPast{ .Exit = start.Origin, .ExitDirection = start.Direction };
            NameOpening(startedPast, world, past.back());
            return startedPast;
        }
        const bool cameBack = LocalCollisionKey{ met->Id, met->Entered } == OtherEnd(past.back());
        if (!cameBack)
            return met;
        if (past.size() == 1)
            return std::nullopt;
        LinkPassage oneFewer = *met;
        NameOpening(oneFewer, world, past[past.size() - 2]);
        return oneFewer;
    }
}

HeldPoint HeldPointFromOwner(const World& world, EntityId owner, const Vec3d& point,
                             const LocalCollisionSets* sets)
{
    HeldPoint held{ .Point = point };
    if (ActiveLinksOf(world).empty() || !world.IsAlive(owner))
        return held;
    const std::optional<Vec3d> middleOfOwner = MiddleOf(world, owner);
    if (!middleOfOwner || (point - *middleOfOwner).SqrMagnitude() > kHeldOriginReach * kHeldOriginReach)
        return held;

    const EntityId crosser = WhoCrossesWith(world, owner);
    Vec3d from = MiddleOf(world, crosser).value_or(*middleOfOwner);
    for (std::size_t hop = 0; hop < LinkPath::MaxHops; ++hop)
    {
        const std::optional<LinkContinuation> past = FirstOpeningBetween(world, crosser, sets, from, held.Point);
        if (!past || !held.Past.Append(LocalCollisionKey{ past->Link->Id, past->Entered }))
            break;
        from = past->Exit;
        held.Point = past->End;
    }
    return held;
}

RayStart RayStartFromOwner(const World& world, EntityId owner, const Vec3d& origin, const Vec3d& direction,
                           const LocalCollisionSets* sets)
{
    const HeldPoint held = HeldPointFromOwner(world, owner, origin, sets);
    RayStart start{ .Origin = held.Point, .Direction = direction, .Past = held.Past };
    for (const LocalCollisionKey& opening : start.Past.Hops())
        start.Direction = MappingFrom(LinkEntered(world, opening), opening.Side).Rotation.RotateVector(start.Direction);
    return start;
}

GravityFrame GravityFrameOfOwnerPast(const World& world, EntityId owner, const LinkPath& openings)
{
    GravityFrame frame = GravityFrameOfRoot(world, owner);
    for (const LocalCollisionKey& opening : openings.Hops())
        frame = GravityFramePast(LinkEntered(world, opening), opening.Side, frame);
    return frame;
}

LinkedRaycastHit RaycastFromOwner(const World& world, EntityId owner, const PhysicsQueries& queries,
                                  const LocalCollisionSets* sets, const Vec3d& origin, const Vec3d& unitDirection,
                                  float maxDistance, const PhysicsQueryFilter& filter)
{
    const RayStart start = RayStartFromOwner(world, owner, origin, unitDirection, sets);
    LinkedRaycastHit ray = RaycastThroughLinks(queries, ActiveLinksOf(world), sets, start.Origin, start.Direction,
                                               maxDistance, filter);
    ray.Through = LastOpeningBeforeHit(world, start, ray.Through);
    return ray;
}
