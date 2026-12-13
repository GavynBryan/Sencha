#include <physics/LinkedPhysicsQueries.h>

#include <math/geometry/3d/RigidMapping.h>
#include <physics/LocalCollisionSets.h>

#include <algorithm>
#include <array>

namespace
{
    struct Stretch
    {
        Vec3d From = Vec3d::Zero();
        Vec3d Direction = Vec3d::Forward();
        // Along the whole path.
        float Start = 0.0f;
        float Length = 0.0f;
        StaticCollisionSource Static{};
        bool PastPassage = false;
        // From this stretch's space to where geometry a set carried here stands, across the passage.
        Transform3f CarriedTo = Transform3f::Identity();
    };

    // Level, entry set, exit set, level (docs/zone/links.md, "Queries through a link").
    struct LinkedPath
    {
        std::optional<LinkPassage> Through;
        std::array<Stretch, 4> Stretches{};
        std::size_t Count = 0;
        bool BeyondReach = false;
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

    // The legs from `from` on: the exit's set while within its reach, then the level's.
    void AddLegsFrom(LinkedPath& path, const Vec3d& from, const Vec3d& direction, float start, float length,
                     float margin, const ApertureFrame& exitFrame, const Transform3f& carriedTo,
                     StaticCollisionSource exitSet, StaticCollisionSource level, bool pastPassage)
    {
        float setTo = 0.0f;
        if (const std::optional<SegmentSpan> inReach =
                SegmentWithinApertureReach(exitFrame, from, from + direction * length, margin))
            setTo = inReach->Leave * length;
        path.Stretches[path.Count++] = { .From = from,
                                         .Direction = direction,
                                         .Start = start,
                                         .Length = setTo,
                                         .Static = exitSet,
                                         .PastPassage = pastPassage,
                                         .CarriedTo = carriedTo };
        path.Stretches[path.Count++] = { .From = from + direction * setTo,
                                         .Direction = direction,
                                         .Start = start + setTo,
                                         .Length = length - setTo,
                                         .Static = level,
                                         .PastPassage = pastPassage };
    }

    LinkedPath PlanPath(std::span<const ResolvedLink> links, const LocalCollisionSets* sets, const Vec3d& origin,
                        const Vec3d& unitDirection, float maxDistance, float shapeRadius, StaticCollisionSource level,
                        LinkEntry entry)
    {
        LinkedPath path;
        path.Stretches[path.Count++] = Stretch{ .From = origin,
                                                .Direction = unitDirection,
                                                .Length = maxDistance,
                                                .Static = level };
        if (links.empty() || !(maxDistance > 0.0f))
            return path;
        path.BeyondReach = sets != nullptr && !(shapeRadius < LocalCollisionSets::QueryShapeReach)
            && ReachesAnAperture(links, *sets, origin, unitDirection, maxDistance, shapeRadius, entry);
        const std::optional<LinkContinuation> through =
            ContinueThroughLinks(links, origin, origin + unitDirection * maxDistance, entry);
        if (!through)
            return path;
        const ResolvedLink& link = *through->Link;
        const DockSide exitSide = through->Entered == DockSide::A ? DockSide::B : DockSide::A;
        std::optional<StaticCollisionSource> entrySet = level;
        std::optional<StaticCollisionSource> exitSet = level;
        if (sets != nullptr)
        {
            const std::optional<StaticCollisionSource> entered = sets->Find({ link.Id, through->Entered });
            const std::optional<StaticCollisionSource> exited = sets->Find({ link.Id, exitSide });
            if (entered && exited)
            {
                entrySet = entered;
                exitSet = exited;
            }
            else if (entry == LinkEntry::Travel)
                return path;
        }

        const Transform3f& mapping = through->Mapping;
        const LinkPassage& passage = path.Through.emplace(
            LinkPassage{ .Id = link.Id,
                         .Link = link.Link,
                         .Entered = through->Entered,
                         .Distance = through->Crossing.Fraction * maxDistance,
                         .Mapping = mapping,
                         .Exit = through->Exit,
                         .ExitDirection = mapping.Rotation.RotateVector(unitDirection) });
        const float left = maxDistance - passage.Distance;
        const bool usesSets = sets != nullptr && shapeRadius < LocalCollisionSets::QueryShapeReach;
        const float margin = usesSets ? LocalCollisionSets::ReachMargin - shapeRadius : -1.0f;
        float entrySetFrom = passage.Distance;
        if (const std::optional<SegmentSpan> near = SegmentWithinApertureReach(
                FrameAt(link, through->Entered), origin, origin + unitDirection * passage.Distance, margin))
            entrySetFrom = near->Enter * passage.Distance;

        path.Count = 0;
        const auto add = [&](const Stretch& stretch) { path.Stretches[path.Count++] = stretch; };
        add({ .From = origin, .Direction = unitDirection, .Length = entrySetFrom, .Static = level });
        add({ .From = origin + unitDirection * entrySetFrom,
              .Direction = unitDirection,
              .Start = entrySetFrom,
              .Length = passage.Distance - entrySetFrom,
              .Static = *entrySet,
              .CarriedTo = mapping });
        AddLegsFrom(path, passage.Exit, passage.ExitDirection, passage.Distance, left, margin,
                    FrameAt(link, exitSide), InverseRigidMapping(mapping), *exitSet, level, true);
        return path;
    }

    // Where something that crossed `link` at `entered` is, in the space it crossed into: from there it
    // meets the exit's set while within its reach, as the legs past a passage do.
    LinkedPath PlanFromExit(const ResolvedLink& link, DockSide entered, const LocalCollisionSets* sets,
                            const Vec3d& origin, const Vec3d& unitDirection, float maxDistance, float shapeRadius,
                            StaticCollisionSource level)
    {
        LinkedPath path;
        path.Stretches[path.Count++] = Stretch{ .From = origin,
                                                .Direction = unitDirection,
                                                .Length = maxDistance,
                                                .Static = level };
        if (sets == nullptr || !(maxDistance > 0.0f) || !(shapeRadius < LocalCollisionSets::QueryShapeReach))
            return path;
        const DockSide exitSide = OtherSide(entered);
        const std::optional<StaticCollisionSource> exitSet = sets->Find({ link.Id, exitSide });
        if (!exitSet)
            return path;
        path.Count = 0;
        AddLegsFrom(path, origin, unitDirection, 0.0f, maxDistance, LocalCollisionSets::ReachMargin - shapeRadius,
                    FrameAt(link, exitSide), InverseRigidMapping(MappingFrom(link, entered)), *exitSet, level, false);
        return path;
    }

    // Geometry a set carried is reported where it stands, on its side of the passage.
    template <typename Hit>
    std::optional<LinkPassage> PlaceHit(Hit& hit, const Stretch& stretch, const std::optional<LinkPassage>& through)
    {
        bool past = stretch.PastPassage;
        if (hit.Carried)
        {
            hit.Point = stretch.CarriedTo.TransformPoint(hit.Point);
            hit.Normal = stretch.CarriedTo.Rotation.RotateVector(hit.Normal);
            hit.Carried = false;
            past = !past;
        }
        return past ? through : std::nullopt;
    }

    PhysicsQueryFilter MeetingStatic(const PhysicsQueryFilter& filter, StaticCollisionSource source)
    {
        PhysicsQueryFilter met = filter;
        met.StaticCollision = source;
        return met;
    }

    LinkedRaycastHit RaycastAlong(const PhysicsQueries& queries, const LinkedPath& path, const Vec3d& origin,
                                  const Vec3d& unitDirection, float maxDistance, const PhysicsQueryFilter& filter)
    {
        if (path.Count == 1)
            return { queries.Raycast(origin, unitDirection, maxDistance, filter), std::nullopt, path.BeyondReach };
        for (std::size_t index = 0; index < path.Count; ++index)
        {
            const Stretch& stretch = path.Stretches[index];
            if (!(stretch.Length > 0.0f))
                continue;
            RaycastHit hit = queries.Raycast(stretch.From, stretch.Direction, stretch.Length,
                                             MeetingStatic(filter, stretch.Static));
            if (!hit.Hit)
                continue;
            hit.Distance += stretch.Start;
            const std::optional<LinkPassage> through = PlaceHit(hit, stretch, path.Through);
            return { hit, through, path.BeyondReach };
        }
        return { RaycastHit{}, path.Through, path.BeyondReach };
    }

    LinkedSweepHit SweepAlong(const PhysicsQueries& queries, const LinkedPath& path, const CollisionShape& shape,
                              const Vec3d& origin, const Quatf& rotation, const Vec3d& unitDirection,
                              float maxDistance, const PhysicsQueryFilter& filter)
    {
        if (path.Count == 1)
            return { queries.SweepShape(shape, origin, rotation, unitDirection, maxDistance, filter), std::nullopt,
                     path.BeyondReach };
        for (std::size_t index = 0; index < path.Count; ++index)
        {
            const Stretch& stretch = path.Stretches[index];
            if (!(stretch.Length > 0.0f))
                continue;
            const Quatf turned = stretch.PastPassage ? path.Through->Mapping.Rotation * rotation : rotation;
            ShapeSweepHit hit = queries.SweepShape(shape, stretch.From, turned, stretch.Direction, stretch.Length,
                                                   MeetingStatic(filter, stretch.Static));
            if (!hit.Hit)
                continue;
            hit.Fraction = (stretch.Start + std::clamp(hit.Fraction, 0.0f, 1.0f) * stretch.Length) / maxDistance;
            const std::optional<LinkPassage> through = PlaceHit(hit, stretch, path.Through);
            return { hit, through, path.BeyondReach };
        }
        return { ShapeSweepHit{}, path.Through, path.BeyondReach };
    }
}

LinkedRaycastHit RaycastThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                     const LocalCollisionSets* sets, const Vec3d& origin, const Vec3d& unitDirection,
                                     float maxDistance, const PhysicsQueryFilter& filter, LinkEntry entry)
{
    return RaycastAlong(queries,
                        PlanPath(links, sets, origin, unitDirection, maxDistance, 0.0f, filter.StaticCollision, entry),
                        origin, unitDirection, maxDistance, filter);
}

LinkedSweepHit SweepShapeThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                      const LocalCollisionSets* sets, const CollisionShape& shape,
                                      const Vec3d& origin, const Quatf& rotation, const Vec3d& unitDirection,
                                      float maxDistance, const PhysicsQueryFilter& filter, LinkEntry entry)
{
    return SweepAlong(queries,
                      PlanPath(links, sets, origin, unitDirection, maxDistance, CollisionShapeBoundingRadius(shape),
                               filter.StaticCollision, entry),
                      shape, origin, rotation, unitDirection, maxDistance, filter);
}

LinkedRaycastHit RaycastFromLinkExit(const PhysicsQueries& queries, const ResolvedLink& link, DockSide entered,
                                     const LocalCollisionSets* sets, const Vec3d& origin, const Vec3d& unitDirection,
                                     float maxDistance, const PhysicsQueryFilter& filter)
{
    return RaycastAlong(queries,
                        PlanFromExit(link, entered, sets, origin, unitDirection, maxDistance, 0.0f,
                                     filter.StaticCollision),
                        origin, unitDirection, maxDistance, filter);
}

LinkedSweepHit SweepShapeFromLinkExit(const PhysicsQueries& queries, const ResolvedLink& link, DockSide entered,
                                      const LocalCollisionSets* sets, const CollisionShape& shape, const Vec3d& origin,
                                      const Quatf& rotation, const Vec3d& unitDirection, float maxDistance,
                                      const PhysicsQueryFilter& filter)
{
    return SweepAlong(queries,
                      PlanFromExit(link, entered, sets, origin, unitDirection, maxDistance,
                                   CollisionShapeBoundingRadius(shape), filter.StaticCollision),
                      shape, origin, rotation, unitDirection, maxDistance, filter);
}
