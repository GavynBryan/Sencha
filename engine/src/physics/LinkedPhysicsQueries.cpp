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
    };

    const ApertureFrame& FrameAt(const ResolvedLink& link, DockSide side)
    {
        return side == DockSide::A ? link.FrameA : link.FrameB;
    }

    LinkedPath PlanPath(std::span<const ResolvedLink> links, const LocalCollisionSets* sets, const Vec3d& origin,
                        const Vec3d& unitDirection, float maxDistance, float shapeRadius, StaticCollisionSource level)
    {
        LinkedPath path;
        path.Stretches[path.Count++] = Stretch{ .From = origin,
                                                .Direction = unitDirection,
                                                .Length = maxDistance,
                                                .Static = level };
        if (links.empty() || !(maxDistance > 0.0f))
            return path;
        const std::optional<LinkContinuation> through =
            ContinueThroughLinks(links, origin, origin + unitDirection * maxDistance);
        if (!through)
            return path;
        const ResolvedLink& link = *through->Link;
        const DockSide exitSide = through->Entered == DockSide::A ? DockSide::B : DockSide::A;
        std::optional<StaticCollisionSource> entrySet = level;
        std::optional<StaticCollisionSource> exitSet = level;
        if (sets != nullptr)
        {
            entrySet = sets->Find({ link.Id, through->Entered });
            exitSet = sets->Find({ link.Id, exitSide });
            if (!entrySet || !exitSet)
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
        float entrySetFrom = passage.Distance;
        float exitSetTo = 0.0f;
        if (sets != nullptr && shapeRadius < LocalCollisionSets::QueryShapeReach)
        {
            const float margin = LocalCollisionSets::ReachMargin - shapeRadius;
            if (const std::optional<SegmentSpan> near = SegmentWithinApertureReach(
                    FrameAt(link, through->Entered), origin, origin + unitDirection * passage.Distance, margin))
                entrySetFrom = near->Enter * passage.Distance;
            if (const std::optional<SegmentSpan> far = SegmentWithinApertureReach(
                    FrameAt(link, exitSide), passage.Exit, passage.Exit + passage.ExitDirection * left, margin))
                exitSetTo = far->Leave * left;
        }

        path.Count = 0;
        const auto add = [&](const Stretch& stretch) { path.Stretches[path.Count++] = stretch; };
        add({ .From = origin, .Direction = unitDirection, .Length = entrySetFrom, .Static = level });
        add({ .From = origin + unitDirection * entrySetFrom,
              .Direction = unitDirection,
              .Start = entrySetFrom,
              .Length = passage.Distance - entrySetFrom,
              .Static = *entrySet,
              .CarriedTo = mapping });
        add({ .From = passage.Exit,
              .Direction = passage.ExitDirection,
              .Start = passage.Distance,
              .Length = exitSetTo,
              .Static = *exitSet,
              .PastPassage = true,
              .CarriedTo = InverseRigidMapping(mapping) });
        add({ .From = passage.Exit + passage.ExitDirection * exitSetTo,
              .Direction = passage.ExitDirection,
              .Start = passage.Distance + exitSetTo,
              .Length = left - exitSetTo,
              .Static = level,
              .PastPassage = true });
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
}

LinkedRaycastHit RaycastThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                     const LocalCollisionSets* sets, const Vec3d& origin, const Vec3d& unitDirection,
                                     float maxDistance, const PhysicsQueryFilter& filter)
{
    const LinkedPath path =
        PlanPath(links, sets, origin, unitDirection, maxDistance, 0.0f, filter.StaticCollision);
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
        return { hit, through };
    }
    return { RaycastHit{}, path.Through };
}

LinkedSweepHit SweepShapeThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                      const LocalCollisionSets* sets, const CollisionShape& shape,
                                      const Vec3d& origin, const Quatf& rotation, const Vec3d& unitDirection,
                                      float maxDistance, const PhysicsQueryFilter& filter)
{
    const LinkedPath path = PlanPath(links, sets, origin, unitDirection, maxDistance,
                                     CollisionShapeBoundingRadius(shape), filter.StaticCollision);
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
        return { hit, through };
    }
    return { ShapeSweepHit{}, path.Through };
}
