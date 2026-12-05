#include <physics/LinkedPhysicsQueries.h>

#include <algorithm>

namespace
{
    std::optional<LinkPassage> PassageAlong(std::span<const ResolvedLink> links, const Vec3d& origin,
                                            const Vec3d& unitDirection, float maxDistance)
    {
        if (links.empty() || !(maxDistance > 0.0f))
            return std::nullopt;
        const std::optional<LinkContinuation> through =
            ContinueThroughLinks(links, origin, origin + unitDirection * maxDistance);
        if (!through)
            return std::nullopt;
        const Transform3f& mapping = through->Entered == DockSide::A ? through->Link->AToB : through->Link->BToA;
        return LinkPassage{ .Id = through->Link->Id,
                            .Link = through->Link->Link,
                            .Entered = through->Entered,
                            .Distance = through->Crossing.Fraction * maxDistance,
                            .Mapping = mapping,
                            .Exit = through->Exit,
                            .ExitDirection = mapping.Rotation.RotateVector(unitDirection) };
    }
}

LinkedRaycastHit RaycastThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                     const Vec3d& origin, const Vec3d& unitDirection, float maxDistance,
                                     const PhysicsQueryFilter& filter)
{
    const std::optional<LinkPassage> passage = PassageAlong(links, origin, unitDirection, maxDistance);
    if (!passage)
        return { queries.Raycast(origin, unitDirection, maxDistance, filter), std::nullopt };

    const RaycastHit near =
        passage->Distance > 0.0f ? queries.Raycast(origin, unitDirection, passage->Distance, filter) : RaycastHit{};
    if (near.Hit)
        return { near, std::nullopt };
    RaycastHit far = queries.Raycast(passage->Exit, passage->ExitDirection, maxDistance - passage->Distance, filter);
    if (far.Hit)
        far.Distance += passage->Distance;
    return { far, passage };
}

LinkedSweepHit SweepShapeThroughLinks(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                                      const CollisionShape& shape, const Vec3d& origin, const Quatf& rotation,
                                      const Vec3d& unitDirection, float maxDistance, const PhysicsQueryFilter& filter)
{
    const std::optional<LinkPassage> passage = PassageAlong(links, origin, unitDirection, maxDistance);
    if (!passage)
        return { queries.SweepShape(shape, origin, rotation, unitDirection, maxDistance, filter), std::nullopt };

    ShapeSweepHit near = passage->Distance > 0.0f
        ? queries.SweepShape(shape, origin, rotation, unitDirection, passage->Distance, filter)
        : ShapeSweepHit{};
    if (near.Hit)
    {
        near.Fraction = std::clamp(near.Fraction, 0.0f, 1.0f) * passage->Distance / maxDistance;
        return { near, std::nullopt };
    }
    const float left = maxDistance - passage->Distance;
    ShapeSweepHit far = queries.SweepShape(shape, passage->Exit, passage->Mapping.Rotation * rotation,
                                           passage->ExitDirection, left, filter);
    if (far.Hit)
        far.Fraction = (passage->Distance + std::clamp(far.Fraction, 0.0f, 1.0f) * left) / maxDistance;
    return { far, passage };
}
