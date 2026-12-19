#include <math/geometry/3d/ApertureFrame.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace
{
    constexpr float kSmallestRotationLength = 1.0e-6f;

    bool Finite(const Vec3d& value)
    {
        return std::isfinite(value.X) && std::isfinite(value.Y) && std::isfinite(value.Z);
    }

    bool Finite(const Quatf& value)
    {
        return std::isfinite(value.X) && std::isfinite(value.Y) && std::isfinite(value.Z) && std::isfinite(value.W);
    }

    Quatf BasisRotation(const ApertureFrame& frame)
    {
        return Quatf::FromBasis(frame.Right, frame.Up, -frame.Normal);
    }
}

const char* ApertureFrameFaultName(ApertureFrameFault fault)
{
    switch (fault)
    {
    case ApertureFrameFault::None: return "valid";
    case ApertureFrameFault::NonFiniteTransform: return "non-finite transform";
    case ApertureFrameFault::DegenerateRotation: return "degenerate rotation";
    case ApertureFrameFault::ScaleNotUnit: return "scale is not one";
    case ApertureFrameFault::InvalidExtents: return "half extents are not finite and positive";
    }
    return "unknown";
}

ApertureFrameFault CheckApertureFrame(const Transform3f& world, Vec2d halfExtents)
{
    if (!Finite(world.Position) || !Finite(world.Rotation) || !Finite(world.Scale))
        return ApertureFrameFault::NonFiniteTransform;
    if (!(world.Rotation.Length() > kSmallestRotationLength))
        return ApertureFrameFault::DegenerateRotation;
    if (!IsRigidMapping(world))
        return ApertureFrameFault::ScaleNotUnit;
    if (!std::isfinite(halfExtents.X) || !std::isfinite(halfExtents.Y) || !(halfExtents.X > 0.0f)
        || !(halfExtents.Y > 0.0f))
        return ApertureFrameFault::InvalidExtents;
    return ApertureFrameFault::None;
}

ApertureFrame MakeApertureFrame(const Transform3f& world, Vec2d halfExtents)
{
    const Quatf rotation = world.Rotation.Normalized();
    return ApertureFrame{
        .Origin = world.Position,
        .Normal = rotation.RotateVector(Vec3d::Forward()).Normalized(),
        .Right = rotation.RotateVector(Vec3d::Right()).Normalized(),
        .Up = rotation.RotateVector(Vec3d::Up()).Normalized(),
        .HalfExtents = halfExtents,
    };
}

bool IsValidApertureFrame(const ApertureFrame& frame)
{
    constexpr float tolerance = ApertureTolerance::Orthonormal;
    const auto unit = [](const Vec3d& axis) {
        return Finite(axis) && std::abs(axis.SqrMagnitude() - 1.0f) <= tolerance;
    };
    return Finite(frame.Origin) && unit(frame.Normal) && unit(frame.Right) && unit(frame.Up)
        && std::abs(frame.Normal.Dot(frame.Right)) <= tolerance && std::abs(frame.Normal.Dot(frame.Up)) <= tolerance
        && std::abs(frame.Right.Dot(frame.Up)) <= tolerance && std::isfinite(frame.HalfExtents.X)
        && std::isfinite(frame.HalfExtents.Y) && frame.HalfExtents.X > 0.0f && frame.HalfExtents.Y > 0.0f;
}

bool ApertureExtentsMatch(const Vec2d& a, const Vec2d& b)
{
    return std::abs(a.X - b.X) <= ApertureTolerance::MatchingExtents
        && std::abs(a.Y - b.Y) <= ApertureTolerance::MatchingExtents;
}

ApertureSide ClassifyApertureSide(const ApertureFrame& frame, const Vec3d& point, float planeTolerance)
{
    const float distance = ApertureSignedDistance(frame, point);
    if (distance > planeTolerance)
        return ApertureSide::Front;
    if (distance < -planeTolerance)
        return ApertureSide::Back;
    return ApertureSide::On;
}

ApertureInterval SphereSupportInterval(const ApertureFrame& frame, const Vec3d& centre, float radius)
{
    const float distance = ApertureSignedDistance(frame, centre);
    return ApertureInterval{ distance - radius, distance + radius };
}

ApertureInterval CapsuleSupportInterval(const ApertureFrame& frame, const Vec3d& a, const Vec3d& b, float radius)
{
    const float first = ApertureSignedDistance(frame, a);
    const float second = ApertureSignedDistance(frame, b);
    return ApertureInterval{ std::min(first, second) - radius, std::max(first, second) + radius };
}

ApertureInterval BoxSupportInterval(const Aabb3d& box, const Vec3d& origin, const Vec3d& axis)
{
    const Vec3d half = box.HalfExtent();
    const float middle = (box.Center() - origin).Dot(axis);
    const float radius = half.X * std::abs(axis.X) + half.Y * std::abs(axis.Y) + half.Z * std::abs(axis.Z);
    return ApertureInterval{ middle - radius, middle + radius };
}

bool BoxReachesApertureFromFront(const ApertureFrame& frame, const Vec3d& centre, const Aabb3d& box)
{
    if (ApertureSignedDistance(frame, centre) < -ApertureTolerance::PlaneSide)
        return false;
    const ApertureInterval depth = BoxSupportInterval(box, frame.Origin, frame.Normal);
    const ApertureInterval across = BoxSupportInterval(box, frame.Origin, frame.Right);
    const ApertureInterval up = BoxSupportInterval(box, frame.Origin, frame.Up);
    return depth.Near <= 0.0f && across.Near <= frame.HalfExtents.X && across.Far >= -frame.HalfExtents.X
        && up.Near <= frame.HalfExtents.Y && up.Far >= -frame.HalfExtents.Y;
}

bool SphereReachesApertureFromFront(const ApertureFrame& frame, const Vec3d& centre, float radius)
{
    if (ApertureSignedDistance(frame, centre) <= ApertureTolerance::PlaneSide)
        return false;
    const Vec2d coordinates = ApertureCoordinates(frame, centre);
    const Vec3d nearest = frame.Origin
        + frame.Right * std::clamp(coordinates.X, -frame.HalfExtents.X, frame.HalfExtents.X)
        + frame.Up * std::clamp(coordinates.Y, -frame.HalfExtents.Y, frame.HalfExtents.Y);
    return (nearest - centre).SqrMagnitude() < radius * radius;
}

Aabb3d ApertureBounds(const ApertureFrame& frame)
{
    const Vec3d right = frame.Right * frame.HalfExtents.X;
    const Vec3d up = frame.Up * frame.HalfExtents.Y;
    Aabb3d bounds = Aabb3d::Empty();
    for (const float u : { -1.0f, 1.0f })
        for (const float v : { -1.0f, 1.0f })
            bounds.ExpandToInclude(frame.Origin + right * u + up * v);
    return bounds;
}

namespace
{
// Whether the box's shadow along the normal meets the rectangle widened by `edgeTolerance`.
bool BoxShadowMeetsRectangle(const ApertureFrame& frame, const Aabb3d& box, float edgeTolerance)
{
    const ApertureInterval across = BoxSupportInterval(box, frame.Origin, frame.Right);
    const ApertureInterval up = BoxSupportInterval(box, frame.Origin, frame.Up);
    const float halfAcross = frame.HalfExtents.X + edgeTolerance;
    const float halfUp = frame.HalfExtents.Y + edgeTolerance;
    return across.Near <= halfAcross && across.Far >= -halfAcross && up.Near <= halfUp && up.Far >= -halfUp;
}
} // namespace

bool BoxStraddlesAperture(const ApertureFrame& frame, const Aabb3d& box, float edgeTolerance)
{
    const ApertureInterval depth = BoxSupportInterval(box, frame.Origin, frame.Normal);
    return depth.Near < 0.0f && depth.Far >= 0.0f && BoxShadowMeetsRectangle(frame, box, edgeTolerance);
}

bool BoxTouchesAperture(const ApertureFrame& frame, const Aabb3d& box, float reach, float edgeTolerance)
{
    const ApertureInterval depth = BoxSupportInterval(box, frame.Origin, frame.Normal);
    return depth.Near <= reach && depth.Far >= -reach && BoxShadowMeetsRectangle(frame, box, edgeTolerance);
}

bool BoxWithinApertureReach(const ApertureFrame& frame, const Aabb3d& box, float margin)
{
    const ApertureInterval depth = BoxSupportInterval(box, frame.Origin, frame.Normal);
    const ApertureInterval across = BoxSupportInterval(box, frame.Origin, frame.Right);
    const ApertureInterval up = BoxSupportInterval(box, frame.Origin, frame.Up);
    return depth.Near >= -margin && depth.Far <= margin && across.Near >= -frame.HalfExtents.X - margin
        && across.Far <= frame.HalfExtents.X + margin && up.Near >= -frame.HalfExtents.Y - margin
        && up.Far <= frame.HalfExtents.Y + margin;
}

namespace
{
    constexpr std::size_t kBoxCorners = 8;
    // At most six of a box's twelve edges cross a plane.
    constexpr std::size_t kMostSectionPoints = 12;

    // Separating axes between the convex hull of `points` (any order) and the
    // rectangle: the rectangle's two, then the normal of every pair of points,
    // which covers every edge of the hull.
    bool PointsMeetRectangle(std::span<const Vec2d> points, Vec2d half)
    {
        if (points.empty())
            return false;
        const auto meets = [&](Vec2d axis) {
            float low = points.front().Dot(axis);
            float high = low;
            for (const Vec2d& point : points)
            {
                low = std::min(low, point.Dot(axis));
                high = std::max(high, point.Dot(axis));
            }
            const float rectangle = half.X * std::abs(axis.X) + half.Y * std::abs(axis.Y);
            return low <= rectangle && high >= -rectangle;
        };
        if (!meets(Vec2d{ 1.0f, 0.0f }) || !meets(Vec2d{ 0.0f, 1.0f }))
            return false;
        for (std::size_t a = 0; a < points.size(); ++a)
            for (std::size_t b = a + 1; b < points.size(); ++b)
            {
                const Vec2d axis{ points[a].Y - points[b].Y, points[b].X - points[a].X };
                if (axis.SqrMagnitude() > 1.0e-12f && !meets(axis))
                    return false;
            }
        return true;
    }
}

bool PlacedBoxReachesThroughAperture(const ApertureFrame& frame, const Aabb3d& local, const Transform3f& pose)
{
    std::array<Vec3d, kBoxCorners> corners{};
    std::array<float, kBoxCorners> depth{};
    for (std::size_t corner = 0; corner < kBoxCorners; ++corner)
    {
        corners[corner] = pose.TransformPoint(Vec3d{ (corner & 1u) != 0 ? local.Max.X : local.Min.X,
                                                     (corner & 2u) != 0 ? local.Max.Y : local.Min.Y,
                                                     (corner & 4u) != 0 ? local.Max.Z : local.Min.Z });
        depth[corner] = ApertureSignedDistance(frame, corners[corner]);
    }
    const auto [nearest, farthest] = std::ranges::minmax(depth);
    if (nearest >= 0.0f)
        return false;

    std::array<Vec2d, kMostSectionPoints> section{};
    std::size_t count = 0;
    if (farthest <= 0.0f)
    {
        for (const Vec3d& corner : corners)
            section[count++] = ApertureCoordinates(frame, corner);
        return PointsMeetRectangle(std::span(section).first(count), frame.HalfExtents);
    }
    // Corners whose indices differ in one bit share an edge.
    for (std::size_t a = 0; a < kBoxCorners; ++a)
        for (std::size_t bit = 1; bit < kBoxCorners; bit <<= 1)
        {
            const std::size_t b = a | bit;
            if (b == a || (depth[a] < 0.0f) == (depth[b] < 0.0f))
                continue;
            const float fraction = depth[a] / (depth[a] - depth[b]);
            section[count++] = ApertureCoordinates(frame, corners[a] + (corners[b] - corners[a]) * fraction);
        }
    return PointsMeetRectangle(std::span(section).first(count), frame.HalfExtents);
}

std::optional<SegmentSpan> SegmentWithinApertureReach(const ApertureFrame& frame, const Vec3d& from, const Vec3d& to,
                                                      float margin)
{
    if (margin < 0.0f)
        return std::nullopt;
    const Vec3d start = from - frame.Origin;
    const Vec3d step = to - from;
    SegmentSpan span{ 0.0f, 1.0f };
    const auto slab = [&](const Vec3d& axis, float half) {
        const float at = start.Dot(axis);
        const float along = step.Dot(axis);
        if (std::abs(along) < 1.0e-12f)
            return std::abs(at) <= half;
        const float first = (-half - at) / along;
        const float second = (half - at) / along;
        span.Enter = std::max(span.Enter, std::min(first, second));
        span.Leave = std::min(span.Leave, std::max(first, second));
        return span.Enter <= span.Leave;
    };
    if (slab(frame.Normal, margin) && slab(frame.Right, frame.HalfExtents.X + margin)
        && slab(frame.Up, frame.HalfExtents.Y + margin))
        return span;
    return std::nullopt;
}

bool CapsuleOverlapsApertureRectangle(const ApertureFrame& frame, const Vec3d& a, const Vec3d& b, float radius,
                                      float margin)
{
    const Vec2d first = ApertureCoordinates(frame, a);
    const Vec2d second = ApertureCoordinates(frame, b);
    const float reach = radius + margin;
    return std::min(first.X, second.X) - reach <= frame.HalfExtents.X
        && std::max(first.X, second.X) + reach >= -frame.HalfExtents.X
        && std::min(first.Y, second.Y) - reach <= frame.HalfExtents.Y
        && std::max(first.Y, second.Y) + reach >= -frame.HalfExtents.Y;
}

std::optional<ApertureCrossing> CrossAperture(const ApertureFrame& frame, const Vec3d& from, const Vec3d& to,
                                              float edgeTolerance)
{
    const float start = ApertureSignedDistance(frame, from);
    const float end = ApertureSignedDistance(frame, to);
    const bool startsInFront = start >= 0.0f;
    const bool endsInFront = end >= 0.0f;
    if (startsInFront == endsInFront)
        return std::nullopt;
    // Opposite sides, so start - end is never zero.
    const float fraction = std::clamp(start / (start - end), 0.0f, 1.0f);
    const Vec3d point = from + (to - from) * fraction;
    const Vec2d coordinates = ApertureCoordinates(frame, point);
    if (!InsideApertureRectangle(frame, coordinates, edgeTolerance))
        return std::nullopt;
    return ApertureCrossing{
        .Fraction = fraction,
        .Point = point,
        .Coordinates = coordinates,
        .Direction = startsInFront ? ApertureCrossingDirection::FrontToBack : ApertureCrossingDirection::BackToFront,
    };
}

std::optional<ApertureCrossing> CrossApertureFromFront(const ApertureFrame& frame, const Vec3d& from,
                                                       const Vec3d& to, float edgeTolerance)
{
    std::optional<ApertureCrossing> crossing = CrossAperture(frame, from, to, edgeTolerance);
    if (!crossing || crossing->Direction != ApertureCrossingDirection::FrontToBack)
        return std::nullopt;
    return crossing;
}

Transform3f ApertureMapping(const ApertureFrame& entry, const ApertureFrame& exit)
{
    const Quatf halfTurnAboutUp{ 0.0f, 1.0f, 0.0f, 0.0f };
    const Quatf rotation = (BasisRotation(exit) * halfTurnAboutUp * BasisRotation(entry).Conjugate()).Normalized();
    return Transform3f{ exit.Origin - rotation.RotateVector(entry.Origin), rotation, Vec3d::One() };
}
