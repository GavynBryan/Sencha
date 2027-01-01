#pragma once

#include <core/containers/ListPool.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/CubicSpline.h>

#include <cstdint>
#include <span>
#include <type_traits>
#include <unordered_map>

class World;

using SplineKnotLists = ListPool<struct SplineKnotListTag, SplineKnot>;

// A curve in its entity's own frame. docs/gameplay/splines.md.
struct SENCHA_COMPONENT("sencha.spline") SENCHA_SAVED Spline
{
    SplineKnotLists::HandleType Knots{};
    bool Closed = false;
};

static_assert(std::is_trivially_copyable_v<Spline>);

template <>
struct ComponentTraits<Spline>
{
    static void OnAdd(Spline& spline, World& world, EntityId entity);
    static void OnRemove(const Spline& spline, World& world, EntityId entity);
};

// The knots of every spline in one World, and the curve through each entity's.
class SplineStore
{
public:
    [[nodiscard]] const SplineKnotLists& Lists() const { return Pool; }
    [[nodiscard]] SplineKnotLists& Lists() { return Pool; }

    void Add(EntityId entity, const Spline& spline);
    void Remove(EntityId entity, const Spline& spline);

    [[nodiscard]] const CubicSpline* CurveOf(EntityId entity) const;
    // Another number, of all curves, each time one is made or put elsewhere at once. Zero for none.
    [[nodiscard]] std::uint64_t RevisionOf(EntityId entity) const;
    void NotePlacedElsewhere(EntityId entity);
    // CubicSpline::LeastScaledBy, worked out again only for another curve or scale.
    [[nodiscard]] float LeastScaledBy(EntityId entity, const Vec3d& scale);
    [[nodiscard]] std::size_t CurveCount() const { return Curves.size(); }

private:
    struct Curve
    {
        CubicSpline Through;
        std::uint64_t Revision = 0;
        Vec3d Scale = Vec3d::One();
        float LeastScaled = 1.0f; // by Scale
        std::uint32_t Rows = 0; // two while a row is replaced, which adds the new before it removes the old
    };

    SplineKnotLists Pool;
    std::uint64_t LastRevision = 0;
    std::unordered_map<EntityId, Curve, EntityIdHash> Curves;
};

// The World's, created on first use.
[[nodiscard]] SplineStore& SplineStoreOf(World& world);

[[nodiscard]] std::span<const SplineKnot> SplineKnotsOf(const World& world, EntityId entity);
// In the entity's own frame; null when it has no spline. Good until its spline is set again or goes.
[[nodiscard]] const CubicSpline* SplineCurveOf(const World& world, EntityId entity);

void SetSpline(World& world, EntityId entity, std::span<const SplineKnot> knots, bool closed);

#if !defined(SENCHA_CODEGEN)
#  include <spline/Spline.sencha.h>
#endif
