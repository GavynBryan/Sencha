#include <spline/Spline.h>

#include <ecs/World.h>

#include <algorithm>
#include <cassert>

void SplineStore::Add(EntityId entity, const Spline& spline)
{
    Pool.Retain(spline.Knots);
    Curve& curve = Curves[entity];
    curve.Through = CubicSpline(Pool.Read(spline.Knots), spline.Closed);
    curve.Revision = ++LastRevision;
    curve.Scale = Vec3d::One();
    curve.LeastScaled = 1.0f;
    ++curve.Rows;
}

void SplineStore::Remove(EntityId entity, const Spline& spline)
{
    if (const auto curve = Curves.find(entity); curve != Curves.end() && --curve->second.Rows == 0)
        Curves.erase(curve);
    Pool.Release(spline.Knots);
}

const CubicSpline* SplineStore::CurveOf(EntityId entity) const
{
    const auto curve = Curves.find(entity);
    return curve != Curves.end() ? &curve->second.Through : nullptr;
}

std::uint64_t SplineStore::RevisionOf(EntityId entity) const
{
    const auto curve = Curves.find(entity);
    return curve != Curves.end() ? curve->second.Revision : 0;
}

void SplineStore::NotePlacedElsewhere(EntityId entity)
{
    if (const auto curve = Curves.find(entity); curve != Curves.end())
        curve->second.Revision = ++LastRevision;
}

float SplineStore::LeastScaledBy(EntityId entity, const Vec3d& scale)
{
    const auto found = Curves.find(entity);
    if (found == Curves.end())
        return 1.0f;
    Curve& curve = found->second;
    if (curve.Scale != scale)
    {
        curve.Scale = scale;
        curve.LeastScaled = curve.Through.LeastScaledBy(scale);
    }
    return curve.LeastScaled;
}

SplineStore& SplineStoreOf(World& world)
{
    return world.EnsureResource<SplineStore>();
}

void ComponentTraits<Spline>::OnAdd(Spline& spline, World& world, EntityId entity)
{
    SplineStoreOf(world).Add(entity, spline);
}

void ComponentTraits<Spline>::OnRemove(const Spline& spline, World& world, EntityId entity)
{
    if (SplineStore* store = world.TryGetResource<SplineStore>())
        store->Remove(entity, spline);
}

std::span<const SplineKnot> SplineKnotsOf(const World& world, EntityId entity)
{
    const Spline* spline = world.IsAlive(entity) ? world.TryGetIfRegistered<Spline>(entity) : nullptr;
    const SplineStore* store = world.TryGetResource<SplineStore>();
    return spline != nullptr && store != nullptr ? store->Lists().Read(spline->Knots) : std::span<const SplineKnot>{};
}

const CubicSpline* SplineCurveOf(const World& world, EntityId entity)
{
    const SplineStore* store = world.TryGetResource<SplineStore>();
    return store != nullptr ? store->CurveOf(entity) : nullptr;
}

void SetSpline(World& world, EntityId entity, std::span<const SplineKnot> knots, bool closed)
{
    assert(std::ranges::all_of(knots, IsWithinReach));
    const Spline made{ .Knots = SplineStoreOf(world).Lists().Make(knots), .Closed = closed };
    if (world.HasComponent<Spline>(entity))
        world.ReplaceComponent<Spline>(entity, made);
    else
        world.AddComponent<Spline>(entity, made);
}
