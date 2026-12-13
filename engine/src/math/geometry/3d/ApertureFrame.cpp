#include <math/geometry/3d/ApertureFrame.h>

#include <algorithm>
#include <cmath>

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

float ApertureSignedDistance(const ApertureFrame& frame, const Vec3d& point)
{
    return (point - frame.Origin).Dot(frame.Normal);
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

Vec2d ApertureCoordinates(const ApertureFrame& frame, const Vec3d& point)
{
    const Vec3d offset = point - frame.Origin;
    return Vec2d{ offset.Dot(frame.Right), offset.Dot(frame.Up) };
}

bool InsideApertureRectangle(const ApertureFrame& frame, const Vec2d& coordinates, float edgeTolerance)
{
    return std::abs(coordinates.X) <= frame.HalfExtents.X + edgeTolerance
        && std::abs(coordinates.Y) <= frame.HalfExtents.Y + edgeTolerance;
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

bool BoxStraddlesAperture(const ApertureFrame& frame, const Aabb3d& box, float edgeTolerance)
{
    const ApertureInterval depth = BoxSupportInterval(box, frame.Origin, frame.Normal);
    const ApertureInterval across = BoxSupportInterval(box, frame.Origin, frame.Right);
    const ApertureInterval up = BoxSupportInterval(box, frame.Origin, frame.Up);
    const float halfAcross = frame.HalfExtents.X + edgeTolerance;
    const float halfUp = frame.HalfExtents.Y + edgeTolerance;
    return depth.Near < 0.0f && depth.Far >= 0.0f && across.Near <= halfAcross && across.Far >= -halfAcross
        && up.Near <= halfUp && up.Far >= -halfUp;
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
