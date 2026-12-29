#include <zone/OwnedRay.h>

#include <ecs/World.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossingAdmission.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>
#include <zone/ZonePlacement.h>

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

    // The last of `past`, all those between the owner and the hit. `met` is where the ray went through one, if it did.
    std::optional<LinkPassage> LastOpeningBeforeHit(const World& world, const RayStart& start, const LinkPath& past,
                                                    const std::optional<LinkPassage>& met)
    {
        if (past.Hops().empty())
            return std::nullopt;
        LinkPassage last = met.value_or(LinkPassage{ .Exit = start.Origin, .ExitDirection = start.Direction });
        NameOpening(last, world, past.Hops().back());
        return last;
    }

    EntityId LastLinkOf(const World& world, const LinkPath& past)
    {
        return past.Hops().empty() ? EntityId{} : LinkEntered(world, past.Hops().back()).Link;
    }

    GravityFrame GravityFrameOfOwnerPast(const World& world, EntityId owner, const LinkPath& openings)
    {
        GravityFrame frame = GravityFrameOfRoot(world, owner);
        for (const LocalCollisionKey& opening : openings.Hops())
            frame = GravityFramePast(LinkEntered(world, opening), opening.Side, frame);
        return frame;
    }

    // Takes `held` through the openings between its owner and it.
    void FollowThroughOpenings(HeldPoint& held, const World& world, EntityId owner, const LocalCollisionSets* sets)
    {
        if (ActiveLinksOf(world).empty() || !world.IsAlive(owner))
            return;
        const std::optional<Vec3d> middleOfOwner = MiddleOf(world, owner);
        if (!middleOfOwner || (held.Point - *middleOfOwner).SqrMagnitude() > kHeldOriginReach * kHeldOriginReach)
            return;

        const EntityId crosser = WhoCrossesWith(world, owner);
        Vec3d from = MiddleOf(world, crosser).value_or(*middleOfOwner);
        for (std::size_t hop = 0; hop < kMostOpeningsToAHeldPoint; ++hop)
        {
            const std::optional<LinkContinuation> past = FirstOpeningBetween(world, crosser, sets, from, held.Point);
            if (!past || !held.Past.Append(LocalCollisionKey{ past->Link->Id, past->Entered }))
                break;
            from = past->Exit;
            held.Point = past->End;
        }
    }
}

HeldPoint HeldPointFromOwner(const World& world, EntityId owner, const Vec3d& point,
                             const LocalCollisionSets* sets)
{
    HeldPoint held{ .Point = point };
    FollowThroughOpenings(held, world, owner, sets);
    held.GravityFrame = GravityFrameOfOwnerPast(world, owner, held.Past);
    return held;
}

std::optional<CrossingEnd> LastOpeningPassed(const World& world, const LinkPath& past)
{
    if (past.Hops().empty())
        return std::nullopt;
    const LocalCollisionKey& last = past.Hops().back();
    return CrossingEndOf(EndOf(LinkEntered(world, last), last.Side));
}

PlaceFromOwner PlaceFromOwnerAt(const World& world, EntityId owner, const Transform3f& pose,
                                const LocalCollisionSets* sets)
{
    const HeldPoint held = HeldPointFromOwner(world, owner, pose.Position, sets);
    PlaceFromOwner place{ .Pose = { held.Point, pose.Rotation, pose.Scale }, .GravityFrame = held.GravityFrame };
    for (const LocalCollisionKey& opening : held.Past.Hops())
        place.Pose.Rotation = MappingFrom(LinkEntered(world, opening), opening.Side).Rotation * place.Pose.Rotation;
    const std::optional<CrossingEnd> passed = LastOpeningPassed(world, held.Past);
    place.Zone = passed && passed->ExitPartition ? passed->ExitPartition : ZonePartitionOf(world, owner, held.Point);
    return place;
}

RayStart RayStartFromOwner(const World& world, EntityId owner, const Vec3d& origin, const Vec3d& direction,
                           const LocalCollisionSets* sets)
{
    const HeldPoint held = HeldPointFromOwner(world, owner, origin, sets);
    RayStart start{ .Origin = held.Point, .Direction = direction, .Past = held.Past, .GravityFrame = held.GravityFrame };
    for (const LocalCollisionKey& opening : start.Past.Hops())
        start.Direction = MappingFrom(LinkEntered(world, opening), opening.Side).Rotation.RotateVector(start.Direction);
    return start;
}

OwnedRaycastHit RaycastFromOwner(const World& world, EntityId owner, const PhysicsQueries& queries,
                                 const LocalCollisionSets* sets, const Vec3d& origin, const Vec3d& unitDirection,
                                 float maxDistance, const PhysicsQueryFilter& filter)
{
    const RayStart start = RayStartFromOwner(world, owner, origin, unitDirection, sets);
    LinkedRaycastHit ray = RaycastThroughLinks(queries, ActiveLinksOf(world), sets, start.Origin, start.Direction,
                                               maxDistance, filter);
    const std::optional<LinkPassage> met = ray.Through;
    const float length = ray.Hit.Hit ? ray.Hit.Distance : maxDistance;
    const OwnedRayStretch first{ .From = start.Origin,
                                 .Direction = start.Direction,
                                 .Length = met ? met->Distance : length,
                                 .PastLink = LastLinkOf(world, start.Past),
                                 .GravityFrame = start.GravityFrame };
    LinkPath past = start.Past;
    std::optional<OwnedRayStretch> beyond;
    if (met)
    {
        (void)past.Append(LocalCollisionKey{ met->Id, met->Entered });
        beyond = OwnedRayStretch{ .From = met->Exit,
                                  .Direction = met->ExitDirection,
                                  .Length = length - met->Distance,
                                  .PastLink = LastLinkOf(world, past),
                                  .GravityFrame = GravityFrameOfOwnerPast(world, owner, past) };
    }
    ray.Through = LastOpeningBeforeHit(world, start, past, met);
    return { .Ray = ray, .First = first, .Beyond = beyond };
}
