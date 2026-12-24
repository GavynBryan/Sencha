#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Triangle3d.h>
#include <math/spatial/BoundsTree.h>

#include <cstdint>
#include <span>
#include <vector>

// Nearest intersection along a ray. Normal is the unit geometric normal from
// the triangle's winding (not flipped toward the ray); Backface reports
// whether the ray struck the winding's far side.
struct TriangleBvhHit
{
    double T = 0.0;
    Vec3d Position;
    Vec3d Normal;
    std::uint32_t Triangle = 0;  // index into Triangles()
    bool Backface = false;
};

// One surface a segment passes through, at T from 0 at its start to 1 at its end.
struct TriangleBvhCrossing
{
    double T = 0.0;
    std::uint32_t Triangle = 0;  // index into Triangles()
    bool Backface = false;       // leaving the solid the triangle bounds
};

// Triangles in the world and a tree over them, for asking what sees what. Built
// once and then only read. The offline bakes ask it what light and sound can
// reach, and a loaded level's acoustics ask it again at run time. Results do
// not depend on build order.
class TriangleBvh
{
public:
    void Build(std::vector<Triangle3d> triangles);

    // True if the open segment (origin, target) is blocked by any triangle
    // strictly between the endpoints. The endpoints are excluded by a small
    // parametric epsilon so a ray lifted off a surface toward a light is not
    // reported as self-occluded, and the light itself is not a blocker.
    bool SegmentOccluded(const Vec3d& origin, const Vec3d& target) const;

    // As SegmentOccluded, but passes over at most a tenth of a millimetre at `from` however long the segment
    // is, and a surface at `to` is in the way.
    bool AirSegmentOccluded(const Vec3d& from, const Vec3d& to) const;

    // Every surface between the endpoints and not within a tenth of a millimetre
    // of either, nearest first, added to `crossings`. A segment through the edge two triangles share meets one surface.
    void AppendCrossings(const Vec3d& origin, const Vec3d& target,
                         std::vector<TriangleBvhCrossing>& crossings) const;

    // Metres to the nearest triangle, or `maxDistance` when none is closer.
    float DistanceToNearest(const Vec3d& point, float maxDistance) const;

    // True when the NEAREST triangle hit along origin + t*direction (unit
    // length not required; t in (max(eps, minT), maxT]) faces away from the
    // ray: seeing a backface first means the point sits inside or underneath
    // solid geometry. The bake uses this to invalidate buried lightmap
    // samples (e.g. floor luxels underneath an overlapping wall brush) so
    // dilation fills them from lit neighbors instead of baking black that
    // bilinear filtering would drag out past the wall base. minT lets a
    // reverse probe skip past the sample's own surface and any flush
    // partners coplanar with it. False on a miss.
    bool FirstHitIsBackface(const Vec3d& origin, const Vec3d& direction,
                            double maxT, double minT = 0.0) const;

    // Nearest triangle hit along origin + t*direction (unit length not
    // required; t in (max(eps, minT), maxT]). False on a miss. The probe
    // bake gathers bounce radiance at the hit and classifies buried probes
    // with it.
    bool FirstHit(const Vec3d& origin, const Vec3d& direction, double maxT,
                  TriangleBvhHit& hit, double minT = 0.0) const;

    bool Empty() const { return Source.empty(); }

    // In the order they were built from.
    std::span<const Triangle3d> Triangles() const { return Source; }

private:
    bool OccludedBetween(const Vec3d& origin, const Vec3d& direction, double minT, double maxT) const;

    // Calls visit(triangle index, t) for the triangles met past minT, and stops when it returns false.
    template <typename Reach, typename Visit>
    void VisitTrianglesMet(const Vec3d& origin, const Vec3d& direction, double minT, const Reach& reach,
                           const Visit& visit) const;

    std::vector<Triangle3d> Source;
    BoundsTree Tree;
};
