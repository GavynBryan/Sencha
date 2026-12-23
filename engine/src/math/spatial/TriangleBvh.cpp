#include <math/spatial/TriangleBvh.h>

#include <math/PositionSpacing.h>
#include <math/geometry/Segment.h>

#include <algorithm>
#include <array>
#include <utility>

namespace
{
    struct DVec
    {
        double X, Y, Z;
    };

    DVec ToDouble(const Vec3d& v) { return { v.X, v.Y, v.Z }; }
    DVec Sub(const DVec& a, const DVec& b) { return { a.X - b.X, a.Y - b.Y, a.Z - b.Z }; }
    DVec Cross(const DVec& a, const DVec& b)
    {
        return { a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X };
    }
    double Dot(const DVec& a, const DVec& b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }

    // Moller-Trumbore, entirely in double: float cross products near a shared
    // triangle edge can put the barycentrics just outside [0, 1] for BOTH
    // triangles, opening one-texel light pinholes through solid walls where a
    // shadow segment grazes the seam. Returns the ray parameter t of the hit
    // (origin + t*dir), or a negative value on miss / degenerate tri.
    double RayTriangleT(const Vec3d& origin, const Vec3d& dir,
                        const Triangle3d& tri)
    {
        constexpr double kParallelEps = 1e-12;
        // Treat a hit infinitesimally outside one triangle's barycentric edge
        // as lying on the shared edge. Without this tolerance a ray can miss
        // both halves of one quad diagonal yet hit the same surface with the
        // opposite diagonal, making baked shadows depend on tessellation.
        // Inputs are floats evaluated in double; 1e-10 is many orders below
        // any authored or bake offset scale while closing that arithmetic gap.
        constexpr double kBarycentricEps = 1e-10;
        const DVec v0 = ToDouble(tri.V0);
        const DVec edge1 = Sub(ToDouble(tri.V1), v0);
        const DVec edge2 = Sub(ToDouble(tri.V2), v0);
        const DVec pvec = Cross(ToDouble(dir), edge2);
        const double det = Dot(edge1, pvec);
        if (det > -kParallelEps && det < kParallelEps)
            return -1.0;
        const double invDet = 1.0 / det;
        const DVec tvec = Sub(ToDouble(origin), v0);
        const double u = Dot(tvec, pvec) * invDet;
        if (u < -kBarycentricEps || u > 1.0 + kBarycentricEps)
            return -1.0;
        const DVec qvec = Cross(tvec, edge1);
        const double v = Dot(ToDouble(dir), qvec) * invDet;
        if (v < -kBarycentricEps || u + v > 1.0 + kBarycentricEps)
            return -1.0;
        return Dot(edge2, qvec) * invDet;
    }

    // A segment's own endpoints do not count as met: a parametric margin at each.
    constexpr double kEndpointEps = 1e-4;

    // The share of a segment passed over at an end: a tenth of a millimetre of it, less when it is under a metre.
    double EndpointMarginOf(const Vec3d& segment)
    {
        return kEndpointEps / std::max(1.0, static_cast<double>(segment.Magnitude()));
    }

    // Hits this close along a ray are at one place.
    double TieWindow(double t) { return 1e-6 * (1.0 + t); }

    bool StrikesBackface(const Triangle3d& triangle, const Vec3d& direction)
    {
        return AreaNormalOf(triangle).Dot(direction) > 0.0f;
    }

    // Whether a point in the triangle's plane is on its outline, within rounding.
    bool LiesOnEdge(const Vec3d& point, const Triangle3d& triangle)
    {
        // Far from the origin rounding moves a point by more than the first of these.
        const float onEdge = std::max(1e-3f, PositionSpacing(point) * 4.0f);
        const std::array<Vec3d, 3> corners = { triangle.V0, triangle.V1, triangle.V2 };
        for (std::size_t i = 0; i < corners.size(); ++i)
            if (SqrDistanceToSegment(point, corners[i], corners[(i + 1) % 3]) <= onEdge * onEdge)
                return true;
        return false;
    }
}

void TriangleBvh::Build(std::vector<Triangle3d> triangles)
{
    Source = std::move(triangles);
    std::vector<BoundsTreeItem> items;
    items.reserve(Source.size());
    for (const Triangle3d& triangle : Source)
        items.push_back({ .Bounds = BoundsOf(triangle), .Centre = CentroidOf(triangle) });
    Tree.Build(items);
}

template <typename Reach, typename Visit>
void TriangleBvh::VisitTrianglesMet(const Vec3d& origin, const Vec3d& direction, double minT, const Reach& reach,
                                    const Visit& visit) const
{
    Tree.VisitAlong(origin, direction, minT, reach,
                    [&](std::uint32_t triangle)
                    {
                        const double t = RayTriangleT(origin, direction, Source[triangle]);
                        return t > minT ? visit(triangle, t) : true;
                    });
}

bool TriangleBvh::FirstHit(const Vec3d& origin, const Vec3d& direction,
                           double maxT, TriangleBvhHit& hit, double minT) const
{
    constexpr double kBaseEps = 1e-4;
    double nearestT = maxT;
    std::uint32_t nearest = 0;
    bool isMet = false;
    bool nearestBackface = false;

    // Flush brush faces produce coincident triangle pairs with opposite
    // windings; a ray crossing that interface hits both at the same t and the
    // winner would otherwise be traversal order. Within this tie window the
    // front face wins, so an open-space ray never reports backface-first at a
    // kissing surface. Of two that face the same way the first of Source wins.
    const auto visit = [&](std::uint32_t triangle, double t)
    {
        const double tie = TieWindow(nearestT);
        if (t > nearestT + tie)
            return true;
        const bool backface = StrikesBackface(Source[triangle], direction);
        const bool nearer = !isMet || t < nearestT - tie;
        const bool winsTie = backface != nearestBackface ? nearestBackface : triangle < nearest;
        if (!nearer && !winsTie)
            return true;
        isMet = true;
        nearestT = nearer ? t : std::min(t, nearestT);
        nearest = triangle;
        nearestBackface = backface;
        return true;
    };
    VisitTrianglesMet(origin, direction, std::max(minT, kBaseEps),
                      [&] { return nearestT + TieWindow(nearestT); }, visit);

    if (!isMet)
        return false;

    const Vec3d normal = AreaNormalOf(Source[nearest]);
    const float length = normal.Magnitude();
    hit.T = nearestT;
    hit.Position = origin + direction * static_cast<float>(nearestT);
    hit.Normal = length > 0.0f ? normal / length : Vec3d(0.0f, 1.0f, 0.0f);
    hit.Triangle = nearest;
    hit.Backface = nearestBackface;
    return true;
}

bool TriangleBvh::FirstHitIsBackface(const Vec3d& origin, const Vec3d& direction,
                                     double maxT, double minT) const
{
    TriangleBvhHit hit;
    return FirstHit(origin, direction, maxT, hit, minT) && hit.Backface;
}

bool TriangleBvh::OccludedBetween(const Vec3d& origin, const Vec3d& direction, double minT, double maxT) const
{
    bool occluded = false;
    VisitTrianglesMet(origin, direction, minT, [&] { return maxT; },
                      [&](std::uint32_t, double t)
                      {
                          occluded = t < maxT;
                          return !occluded;
                      });
    return occluded;
}

bool TriangleBvh::SegmentOccluded(const Vec3d& origin, const Vec3d& target) const
{
    return OccludedBetween(origin, target - origin, kEndpointEps, 1.0 - kEndpointEps);
}

bool TriangleBvh::AirSegmentOccluded(const Vec3d& from, const Vec3d& to) const
{
    constexpr double kPastEnd = 1.0 + 1e-9;
    return OccludedBetween(from, to - from, EndpointMarginOf(to - from), kPastEnd);
}

void TriangleBvh::AppendCrossings(const Vec3d& origin, const Vec3d& target,
                                  std::vector<TriangleBvhCrossing>& crossings) const
{
    const Vec3d direction = target - origin;
    const std::size_t first = crossings.size();
    const double margin = EndpointMarginOf(direction);
    VisitTrianglesMet(origin, direction, margin, [&] { return 1.0 - margin; },
                      [&](std::uint32_t triangle, double t)
                      {
                          if (t < 1.0 - margin)
                              crossings.push_back({ t, triangle, StrikesBackface(Source[triangle], direction) });
                          return true;
                      });
    std::sort(crossings.begin() + static_cast<std::ptrdiff_t>(first), crossings.end(),
              [](const TriangleBvhCrossing& a, const TriangleBvhCrossing& b)
              { return a.T != b.T ? a.T < b.T : a.Triangle < b.Triangle; });

    // Two crossings are one only where a surface is split into two triangles: the same way, on an edge of both.
    // Where two solids share a stretch of surface they stay two.
    std::size_t kept = first;
    for (std::size_t i = first; i < crossings.size(); ++i)
    {
        const TriangleBvhCrossing& crossing = crossings[i];
        const Vec3d at = origin + direction * static_cast<float>(crossing.T);
        bool repeats = false;
        for (std::size_t j = kept; j-- > first && !repeats
                                   && crossing.T - crossings[j].T <= TieWindow(crossing.T);)
            repeats = crossings[j].Backface == crossing.Backface
                   && LiesOnEdge(at, Source[crossing.Triangle]) && LiesOnEdge(at, Source[crossings[j].Triangle]);
        if (!repeats)
            crossings[kept++] = crossing;
    }
    crossings.resize(kept);
}

float TriangleBvh::DistanceToNearest(const Vec3d& point, float maxDistance) const
{
    float nearest = maxDistance;
    Tree.VisitNear(point, [&] { return nearest; },
                   [&](std::uint32_t triangle)
                   {
                       const Vec3d onTriangle = NearestPointOnTriangle(point, Source[triangle]);
                       nearest = std::min(nearest, Vec3d::Distance(point, onTriangle));
                   });
    return nearest;
}
