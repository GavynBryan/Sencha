#include <physics/LinkedPhysicsQueries.h>

#include <math/geometry/3d/RigidMapping.h>
#include <physics/LocalCollisionSets.h>

#include <algorithm>
#include <array>
#include <utility>

namespace
{
    // A straight part of a query's path in one space: up to a passage, or on from an exit.
    struct Leg
    {
        Vec3d From = Vec3d::Zero();
        Vec3d Direction = Vec3d::Forward();
        // Along the whole path.
        float Start = 0.0f;
        float Length = 0.0f;
        // Past a passage this query made, or one made before it.
        bool PastPassage = false;
        // The aperture the leg ends by entering, or began by leaving.
        const ResolvedLink* Passed = nullptr;
        DockSide PassedSide = DockSide::A;
    };

    struct LinkedPath
    {
        std::optional<LinkPassage> Through;
        std::array<Leg, 2> Legs{};
        std::size_t Count = 0;
        bool BeyondReach = false;
        // The sets its legs meet at an opening; none when the level is met throughout.
        const LocalCollisionSets* Sets = nullptr;
    };

    // Where along a leg the shape could touch an aperture's opening, and what it meets there.
    struct Opening
    {
        float From = 0.0f;
        float To = 0.0f;
        StaticCollisionSource Set{};
        const ResolvedLink* Link = nullptr;
        DockSide Side = DockSide::A;
    };

    struct Stretch
    {
        float To = 0.0f;
        std::optional<Opening> At{};
    };

    const ApertureFrame& FrameAt(const ResolvedLink& link, DockSide side)
    {
        return side == DockSide::A ? link.FrameA : link.FrameB;
    }

    // Whether a shape swept from `origin` along `unitDirection` reaches, from in front, the plane of an aperture
    // a traveller may enter whose set is built: the choice `LocalCollisionSets::Choose` makes for a character.
    bool ReachesAnAperture(std::span<const ResolvedLink> links, const LocalCollisionSets& sets, const Vec3d& origin,
                           const Vec3d& unitDirection, float maxDistance, float shapeRadius, LinkEntry entry)
    {
        const Vec3d grow(shapeRadius, shapeRadius, shapeRadius);
        const Aabb3d swept = Aabb3d::FromCenterHalfExtent(origin, grow)
                                 .ExpandedToInclude(Aabb3d::FromCenterHalfExtent(origin + unitDirection * maxDistance,
                                                                                 grow));
        for (const ResolvedLink& link : links)
            for (const DockSide side : { DockSide::A, DockSide::B })
                if (Enters(entry, link, side) && sets.Find({ link.Id, side })
                    && BoxReachesApertureFromFront(FrameAt(link, side), origin, swept))
                    return true;
        return false;
    }

    // The links a query meets and how it meets them.
    struct LinkedQuery
    {
        std::span<const ResolvedLink> Links;
        const LocalCollisionSets* Sets = nullptr;
        float ShapeRadius = 0.0f;
        StaticCollisionSource Level{};
        LinkEntry Entry = LinkEntry::Travel;
    };

    LinkPassage PassageOf(const LinkContinuation& through, const Vec3d& unitDirection, float distance)
    {
        return { .Id = through.Link->Id,
                 .Link = through.Link->Link,
                 .Entered = through.Entered,
                 .Distance = distance,
                 .Mapping = through.Mapping,
                 .Exit = through.Exit,
                 .ExitDirection = through.Mapping.Rotation.RotateVector(unitDirection) };
    }

    // An aperture the leg does not pass is open to a shape in front of it that may enter it, or is leaving
    // it, unless the shape's centre goes in: that would be a second passage, and it is solid to it.
    std::optional<Opening> OpeningAlong(const LinkedQuery& query, const Leg& leg, const ResolvedLink& link,
                                        DockSide side)
    {
        const ApertureFrame& frame = FrameAt(link, side);
        const Vec3d end = leg.From + leg.Direction * leg.Length;
        const std::optional<SegmentSpan> near = SegmentWithinApertureReach(
            frame, leg.From, end, query.ShapeRadius + ApertureTolerance::CollisionCut);
        if (!near)
            return std::nullopt;
        Opening opening{ .From = near->Enter * leg.Length, .To = near->Leave * leg.Length, .Link = &link, .Side = side };
        if (leg.Passed != &link || leg.PassedSide != side)
        {
            const float height = ApertureSignedDistance(frame, leg.From);
            const float rising = leg.Direction.Dot(frame.Normal);
            const bool leaving = rising > 0.0f;
            if (height < -ApertureTolerance::PlaneSide || (!leaving && !Enters(query.Entry, link, side))
                || CrossApertureFromFront(frame, leg.From, end))
                return std::nullopt;
            if (rising < 0.0f)
                opening.To = std::min(opening.To, (height + ApertureTolerance::PlaneSide) / -rising);
        }
        const std::optional<StaticCollisionSource> set = query.Sets->Find({ link.Id, side });
        if (!set || !(opening.From < opening.To))
            return std::nullopt;
        opening.Set = *set;
        return opening;
    }

    // The leg from `from` to where what it meets next changes. Of openings it could touch at once, it
    // meets the one it passes, else the first in link order.
    Stretch StretchFrom(const LinkedQuery& query, const LinkedPath& path, const Leg& leg, float from)
    {
        Stretch stretch{ .To = leg.Length };
        if (path.Sets == nullptr)
            return stretch;
        const auto meet = [&](const ResolvedLink& link, DockSide side) {
            const std::optional<Opening> opening = OpeningAlong(query, leg, link, side);
            if (!opening || opening->To <= from)
                return;
            if (opening->From > from)
                stretch.To = std::min(stretch.To, opening->From);
            else if (!stretch.At)
                stretch.At = opening;
        };
        if (leg.Passed != nullptr)
            meet(*leg.Passed, leg.PassedSide);
        for (const ResolvedLink& link : query.Links)
            for (const DockSide side : { DockSide::A, DockSide::B })
                if (leg.Passed == nullptr || link.Id != leg.Passed->Id || side != leg.PassedSide)
                    meet(link, side);
        if (stretch.At)
            stretch.To = std::min(stretch.To, stretch.At->To);
        return stretch;
    }

    LinkedPath PlanPath(const LinkedQuery& query, const Vec3d& origin, const Vec3d& unitDirection, float maxDistance)
    {
        LinkedPath path;
        path.Legs[path.Count++] = Leg{ .From = origin, .Direction = unitDirection, .Length = maxDistance };
        if (query.Links.empty() || !(maxDistance > 0.0f))
            return path;
        if (query.Sets != nullptr && query.ShapeRadius < LocalCollisionSets::QueryShapeReach)
            path.Sets = query.Sets;
        path.BeyondReach = query.Sets != nullptr && path.Sets == nullptr
            && ReachesAnAperture(query.Links, *query.Sets, origin, unitDirection, maxDistance, query.ShapeRadius,
                                 query.Entry);
        const std::optional<LinkContinuation> through =
            ContinueThroughLinks(query.Links, origin, origin + unitDirection * maxDistance, query.Entry);
        if (!through)
            return path;
        const ResolvedLink& link = *through->Link;
        if (query.Sets != nullptr && query.Entry == LinkEntry::Travel && !query.Sets->Find({ link.Id, through->Entered }))
            return path;

        const LinkPassage& passage =
            path.Through.emplace(PassageOf(*through, unitDirection, through->Crossing.Fraction * maxDistance));
        path.Legs[0].Length = passage.Distance;
        path.Legs[0].Passed = &link;
        path.Legs[0].PassedSide = through->Entered;
        path.Legs[path.Count++] = Leg{ .From = passage.Exit,
                                       .Direction = passage.ExitDirection,
                                       .Start = passage.Distance,
                                       .Length = maxDistance - passage.Distance,
                                       .PastPassage = true,
                                       .Passed = &link,
                                       .PassedSide = OtherSide(through->Entered) };
        return path;
    }

    LinkedPath PlanFromExit(const LinkedQuery& query, const ResolvedLink& link, DockSide entered, const Vec3d& origin,
                            const Vec3d& unitDirection, float maxDistance)
    {
        LinkedPath path;
        path.Legs[path.Count++] = Leg{ .From = origin,
                                       .Direction = unitDirection,
                                       .Length = maxDistance,
                                       .PastPassage = true,
                                       .Passed = &link,
                                       .PassedSide = OtherSide(entered) };
        if (maxDistance > 0.0f && query.ShapeRadius < LocalCollisionSets::QueryShapeReach)
            path.Sets = query.Sets;
        return path;
    }

    // A shape whose front is through an opening crosses at the opening's nearest point, within its own radius.
    LinkPassage PassageWhereTouching(const Leg& leg, const Opening& opening, float distance)
    {
        const ApertureFrame& frame = FrameAt(*opening.Link, opening.Side);
        const Vec2d centre = ApertureCoordinates(frame, leg.From + leg.Direction * distance);
        const Vec3d nearest = frame.Origin
            + frame.Right * std::clamp(centre.X, -frame.HalfExtents.X, frame.HalfExtents.X)
            + frame.Up * std::clamp(centre.Y, -frame.HalfExtents.Y, frame.HalfExtents.Y);
        const Transform3f& mapping = MappingFrom(*opening.Link, opening.Side);
        return PassageOf({ .Link = opening.Link,
                           .Entered = opening.Side,
                           .Mapping = mapping,
                           .Exit = mapping.TransformPoint(nearest) },
                         leg.Direction, leg.Start + distance);
    }

    // Places a hit made `distance` along the leg. Geometry a set carried is reported where it stands when the
    // shape is entering by that opening, or began by leaving it; else where the shape touched it.
    template <typename Hit>
    std::optional<LinkPassage> PlaceHit(Hit& hit, const LinkedPath& path, const Leg& leg, const Stretch& stretch,
                                        float distance)
    {
        const std::optional<LinkPassage> behind = leg.PastPassage ? path.Through : std::nullopt;
        if (!std::exchange(hit.Carried, false))
            return behind;
        const Opening& opening = *stretch.At;
        const bool entering =
            !leg.PastPassage && leg.Direction.Dot(FrameAt(*opening.Link, opening.Side).Normal) < 0.0f;
        const bool left = leg.PastPassage && leg.Passed == opening.Link && leg.PassedSide == opening.Side;
        if (!entering && !left)
            return behind;
        const Transform3f& carriedTo = MappingFrom(*opening.Link, opening.Side);
        hit.Point = carriedTo.TransformPoint(hit.Point);
        hit.Normal = carriedTo.Rotation.RotateVector(hit.Normal);
        return entering ? std::optional(PassageWhereTouching(leg, opening, distance)) : std::nullopt;
    }

    PhysicsQueryFilter MeetingStatic(const PhysicsQueryFilter& filter, StaticCollisionSource source)
    {
        PhysicsQueryFilter met = filter;
        met.StaticCollision = source;
        return met;
    }

    LinkedRaycastHit RaycastAlong(const PhysicsQueries& queries, const LinkedQuery& query, const LinkedPath& path,
                                  const Vec3d& origin, const Vec3d& unitDirection, float maxDistance,
                                  const PhysicsQueryFilter& filter)
    {
        if (path.Count == 1 && path.Sets == nullptr)
            return { queries.Raycast(origin, unitDirection, maxDistance, filter), std::nullopt, path.BeyondReach };
        for (const Leg& leg : std::span(path.Legs).first(path.Count))
            for (float at = 0.0f; at < leg.Length;)
            {
                const Stretch stretch = StretchFrom(query, path, leg, at);
                RaycastHit hit = queries.Raycast(leg.From + leg.Direction * at, leg.Direction, stretch.To - at,
                                                 MeetingStatic(filter, stretch.At ? stretch.At->Set : query.Level));
                if (hit.Hit)
                {
                    const float distance = at + hit.Distance;
                    hit.Distance = leg.Start + distance;
                    const std::optional<LinkPassage> through = PlaceHit(hit, path, leg, stretch, distance);
                    return { hit, through, path.BeyondReach };
                }
                at = stretch.To;
            }
        return { RaycastHit{}, path.Through, path.BeyondReach };
    }

    LinkedSweepHit SweepAlong(const PhysicsQueries& queries, const LinkedQuery& query, const LinkedPath& path,
                              const CollisionShape& shape, const Vec3d& origin, const Quatf& rotation,
                              const Vec3d& unitDirection, float maxDistance, const PhysicsQueryFilter& filter)
    {
        if (path.Count == 1 && path.Sets == nullptr)
            return { queries.SweepShape(shape, origin, rotation, unitDirection, maxDistance, filter), std::nullopt,
                     path.BeyondReach };
        for (const Leg& leg : std::span(path.Legs).first(path.Count))
        {
            const Quatf turned = leg.PastPassage && path.Through ? path.Through->Mapping.Rotation * rotation : rotation;
            for (float at = 0.0f; at < leg.Length;)
            {
                const Stretch stretch = StretchFrom(query, path, leg, at);
                const float length = stretch.To - at;
                ShapeSweepHit hit = queries.SweepShape(shape, leg.From + leg.Direction * at, turned, leg.Direction, length,
                                                       MeetingStatic(filter, stretch.At ? stretch.At->Set : query.Level));
                if (hit.Hit)
                {
                    const float distance = at + std::clamp(hit.Fraction, 0.0f, 1.0f) * length;
                    if (length != maxDistance)
                        hit.Fraction = (leg.Start + distance) / maxDistance;
                    const std::optional<LinkPassage> through = PlaceHit(hit, path, leg, stretch, distance);
                    return { hit, through, path.BeyondReach };
                }
                at = stretch.To;
            }
        }
        return { ShapeSweepHit{}, path.Through, path.BeyondReach };
    }
}

LinkedRaycastHit RaycastThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                     const LocalCollisionSets* sets, const Vec3d& origin, const Vec3d& unitDirection,
                                     float maxDistance, const PhysicsQueryFilter& filter, LinkEntry entry)
{
    const LinkedQuery query{ .Links = links, .Sets = sets, .Level = filter.StaticCollision, .Entry = entry };
    return RaycastAlong(queries, query, PlanPath(query, origin, unitDirection, maxDistance), origin, unitDirection,
                        maxDistance, filter);
}

LinkedSweepHit SweepShapeThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                      const LocalCollisionSets* sets, const CollisionShape& shape,
                                      const Vec3d& origin, const Quatf& rotation, const Vec3d& unitDirection,
                                      float maxDistance, const PhysicsQueryFilter& filter, LinkEntry entry)
{
    const LinkedQuery query{ .Links = links,
                             .Sets = sets,
                             .ShapeRadius = CollisionShapeBoundingRadius(shape),
                             .Level = filter.StaticCollision,
                             .Entry = entry };
    return SweepAlong(queries, query, PlanPath(query, origin, unitDirection, maxDistance), shape, origin, rotation,
                      unitDirection, maxDistance, filter);
}

LinkedRaycastHit RaycastFromLinkExit(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                     const ResolvedLink& link, DockSide entered, const LocalCollisionSets* sets,
                                     const Vec3d& origin, const Vec3d& unitDirection, float maxDistance,
                                     const PhysicsQueryFilter& filter, LinkEntry entry)
{
    const LinkedQuery query{ .Links = links, .Sets = sets, .Level = filter.StaticCollision, .Entry = entry };
    return RaycastAlong(queries, query, PlanFromExit(query, link, entered, origin, unitDirection, maxDistance), origin,
                        unitDirection, maxDistance, filter);
}

LinkedSweepHit SweepShapeFromLinkExit(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                      const ResolvedLink& link, DockSide entered, const LocalCollisionSets* sets,
                                      const CollisionShape& shape, const Vec3d& origin, const Quatf& rotation,
                                      const Vec3d& unitDirection, float maxDistance, const PhysicsQueryFilter& filter,
                                      LinkEntry entry)
{
    const LinkedQuery query{ .Links = links,
                             .Sets = sets,
                             .ShapeRadius = CollisionShapeBoundingRadius(shape),
                             .Level = filter.StaticCollision,
                             .Entry = entry };
    return SweepAlong(queries, query, PlanFromExit(query, link, entered, origin, unitDirection, maxDistance), shape,
                      origin, rotation, unitDirection, maxDistance, filter);
}
