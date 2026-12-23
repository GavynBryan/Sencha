#pragma once

#include <math/PositionSpacing.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/RigidMapping.h>
#include <math/geometry/3d/Transform3d.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

// A rectangle in a plane with a front side, as a link joins two of them. The
// conventions are pinned in docs/zone/links.md, "Frame convention".
struct ApertureFrame
{
    Vec3d Origin = Vec3d::Zero();
    Vec3d Normal = Vec3d::Forward();
    Vec3d Right = Vec3d::Right();
    Vec3d Up = Vec3d::Up();
    Vec2d HalfExtents{ 1.0f, 1.0f };

    friend bool operator==(const ApertureFrame&, const ApertureFrame&) = default;
};

namespace ApertureTolerance
{
    // Metres either side of the plane that count as on it.
    inline constexpr float PlaneSide = 1.0e-4f;
    // Metres past the rectangle's edge that still count as inside it.
    inline constexpr float RectangleEdge = 1.0e-4f;
    // Metres inside the rectangle's edge that light must pass to be carried
    // through, so the authored rim around an opening wins at its edge.
    inline constexpr float TransmissionInset = 1.0e-3f;
    // Metres, absolute, within which geometry next to the plane covers the
    // aperture; see docs/renderer/baked-lighting.md, "Tolerances".
    inline constexpr float Cover = 2.0e-4f;
    inline constexpr float UnitScale = kRigidScaleTolerance;
    inline constexpr float Upright = kUprightCosineTolerance;
    // Half extents of two linked apertures may differ by this many metres.
    inline constexpr float MatchingExtents = 1.0e-3f;
    // How far a stored frame's axes may stray from unit length and from square.
    inline constexpr float Orthonormal = 1.0e-3f;
    // Metres a capsule centre must stay inside the rectangle beyond its radius
    // to pass through it.
    inline constexpr float CapsuleFit = 1.0e-3f;
    // Metres in front of the exit plane a crossing capsule's centre is placed, at least.
    inline constexpr float ExitSeparation = 0.02f;
    // Metres a crossing capsule must stand clear of the plane before the crossing ends.
    inline constexpr float ClearHysteresis = 0.05f;
    // Metres in front of the plane a surface must reach to stay in a local
    // collision set, inside the rectangle and everywhere on the far side: the face
    // of a wall the aperture is set on does not.
    inline constexpr float CollisionCut = 0.01f;
    // Metres in front of the plane within which a surface across the aperture's
    // centre is taken for the face of a wall the aperture is set too far into.
    inline constexpr float EmbeddedDepth = 0.25f;
    // Metres a capsule is shrunk by when asked whether it has room, so the floor
    // it stands on and a wall it brushes do not count against it.
    inline constexpr float CapsuleRoom = 0.05f;
    // Cosine of the steepest an aperture may lie and still be an opening in a floor.
    inline constexpr float FacesUp = 0.70710678f;
}

// The edge tolerance within which a capsule's centre passes the rectangle with room for the rest of it.
[[nodiscard]] constexpr float CapsuleFitTolerance(float radius)
{
    return -(radius + ApertureTolerance::CapsuleFit);
}

enum class ApertureFrameFault : std::uint8_t
{
    None,
    NonFiniteTransform,
    DegenerateRotation,
    ScaleNotUnit,
    InvalidExtents,
};

[[nodiscard]] const char* ApertureFrameFaultName(ApertureFrameFault fault);

// Finite translation and rotation, a rotation that normalizes, unit scale, and
// half extents that are finite and positive.
[[nodiscard]] ApertureFrameFault CheckApertureFrame(const Transform3f& world, Vec2d halfExtents);

// The frame of an aperture whose world transform passes CheckApertureFrame.
[[nodiscard]] ApertureFrame MakeApertureFrame(const Transform3f& world, Vec2d halfExtents);

// A stored frame, as a manifest holds one: a finite origin, unit axes square to
// each other, and finite positive half extents.
[[nodiscard]] bool IsValidApertureFrame(const ApertureFrame& frame);

// Whether two apertures are the same size, as the two ends of a link must be.
[[nodiscard]] bool ApertureExtentsMatch(const Vec2d& a, const Vec2d& b);

enum class ApertureSide : std::uint8_t
{
    Front,
    On,
    Back,
};

[[nodiscard]] inline float ApertureSignedDistance(const ApertureFrame& frame, const Vec3d& point)
{
    return (point - frame.Origin).Dot(frame.Normal);
}
[[nodiscard]] ApertureSide ClassifyApertureSide(const ApertureFrame& frame, const Vec3d& point,
                                                float planeTolerance = ApertureTolerance::PlaneSide);
// The most a point computed to stand on the plane may read off it once stored, in metres
// (docs/zone/links.md, "Far from the world's origin").
[[nodiscard]] inline float ApertureReadBackError(const ApertureFrame& frame)
{
    constexpr float kSpacings = 2.0f;
    return kSpacings * PositionSpacing(frame.Origin, frame.HalfExtents.X + frame.HalfExtents.Y);
}
// How far in front of the plane a point is placed so that it reads back as in front of it.
[[nodiscard]] inline float ApertureStandOff(const ApertureFrame& frame)
{
    return std::max(ApertureTolerance::PlaneSide, ApertureReadBackError(frame));
}
// The point moved along the normal to the stand-off, from wherever it is on either side.
[[nodiscard]] inline Vec3d MovedToApertureStandOff(const ApertureFrame& frame, const Vec3d& point)
{
    return point + frame.Normal * (ApertureStandOff(frame) - ApertureSignedDistance(frame, point));
}
// How far along its way, 0 to 1, what was at `before` met the plane of `entry` and came out of `exit`'s to reach
// `after`. `otherwise` where the two are no distance apart.
[[nodiscard]] inline float FractionAtLinkedPlanes(const ApertureFrame& entry, const ApertureFrame& exit,
                                                  const Vec3d& before, const Vec3d& after, float otherwise)
{
    const float toPlane = ApertureSignedDistance(entry, before);
    const float past = ApertureSignedDistance(exit, after);
    return toPlane + past > 0.0f ? std::clamp(toPlane / (toPlane + past), 0.0f, 1.0f) : otherwise;
}
// The point's right and up coordinates in the aperture's plane.
[[nodiscard]] inline Vec2d ApertureCoordinates(const ApertureFrame& frame, const Vec3d& point)
{
    const Vec3d offset = point - frame.Origin;
    return Vec2d{ offset.Dot(frame.Right), offset.Dot(frame.Up) };
}
// The point of the plane at those coordinates.
[[nodiscard]] inline Vec3d AperturePoint(const ApertureFrame& frame, const Vec2d& coordinates)
{
    return frame.Origin + frame.Right * coordinates.X + frame.Up * coordinates.Y;
}
// The point of the rectangle nearest `point`.
[[nodiscard]] inline Vec3d NearestPointInAperture(const ApertureFrame& frame, const Vec3d& point)
{
    const Vec2d coordinates = ApertureCoordinates(frame, point);
    return AperturePoint(frame, { std::clamp(coordinates.X, -frame.HalfExtents.X, frame.HalfExtents.X),
                                  std::clamp(coordinates.Y, -frame.HalfExtents.Y, frame.HalfExtents.Y) });
}
// The point of the rectangle's edge nearest `point`.
[[nodiscard]] inline Vec3d NearestPointOnApertureEdge(const ApertureFrame& frame, const Vec3d& point)
{
    Vec2d edge = ApertureCoordinates(frame, NearestPointInAperture(frame, point));
    const float beside = frame.HalfExtents.X - std::abs(edge.X);
    const float above = frame.HalfExtents.Y - std::abs(edge.Y);
    if (beside < above)
        edge.X = std::copysign(frame.HalfExtents.X, edge.X);
    else
        edge.Y = std::copysign(frame.HalfExtents.Y, edge.Y);
    return AperturePoint(frame, edge);
}
// The same rectangle with its other side in front, turned about Up.
[[nodiscard]] inline ApertureFrame ApertureFromBehind(ApertureFrame frame)
{
    frame.Normal = -frame.Normal;
    frame.Right = -frame.Right;
    return frame;
}
[[nodiscard]] inline bool InsideApertureRectangle(const ApertureFrame& frame, const Vec2d& coordinates,
                                                  float edgeTolerance = ApertureTolerance::RectangleEdge)
{
    return std::abs(coordinates.X) <= frame.HalfExtents.X + edgeTolerance
        && std::abs(coordinates.Y) <= frame.HalfExtents.Y + edgeTolerance;
}

// The nearest and farthest signed distances a shape reaches along the normal.
struct ApertureInterval
{
    float Near = 0.0f;
    float Far = 0.0f;
};

[[nodiscard]] ApertureInterval SphereSupportInterval(const ApertureFrame& frame, const Vec3d& centre, float radius);
// A capsule is the points within `radius` of the segment from `a` to `b`.
[[nodiscard]] ApertureInterval CapsuleSupportInterval(const ApertureFrame& frame, const Vec3d& a, const Vec3d& b,
                                                      float radius);
// Whether the aperture lies in a floor for something whose up is the unit vector `up`.
[[nodiscard]] inline bool ApertureFacesUp(const ApertureFrame& frame, const Vec3d& up)
{
    return frame.Normal.Dot(up) >= ApertureTolerance::FacesUp;
}
// The box around the aperture's rectangle.
[[nodiscard]] Aabb3d ApertureBounds(const ApertureFrame& frame);
// The nearest and farthest a box reaches from `origin` along a unit `axis`.
[[nodiscard]] ApertureInterval BoxSupportInterval(const Aabb3d& box, const Vec3d& origin, const Vec3d& axis);
// Whether a box whose centre is `centre` meets the aperture's prism from in front:
// the centre is not behind the plane, and the box reaches the plane within the rectangle.
[[nodiscard]] bool BoxReachesApertureFromFront(const ApertureFrame& frame, const Vec3d& centre, const Aabb3d& box);
// Whether a point in front of the plane stands within `radius` of the rectangle.
[[nodiscard]] bool SphereReachesApertureFromFront(const ApertureFrame& frame, const Vec3d& centre, float radius);
// Whether a box reaches both sides of the plane across the rectangle widened by
// `edgeTolerance`: whether a segment inside it may cross the aperture.
[[nodiscard]] bool BoxStraddlesAperture(const ApertureFrame& frame, const Aabb3d& box,
                                        float edgeTolerance = ApertureTolerance::RectangleEdge);
// Whether a box comes within `reach` of the plane across the rectangle widened by `edgeTolerance`.
[[nodiscard]] bool BoxTouchesAperture(const ApertureFrame& frame, const Aabb3d& box, float reach,
                                      float edgeTolerance);
// Whether the box lies inside the aperture's rectangle grown by `margin` on every
// side, and `margin` either side of its plane.
[[nodiscard]] bool BoxWithinApertureReach(const ApertureFrame& frame, const Aabb3d& box, float margin);

// Metres past an aperture's rectangle, and in front of its plane, within which a
// root may have a mesh reaching through it.
inline constexpr float kStraddlingRootReach = 2.5f;

// Whether `point` is not behind the plane, and lies within `reach` of the rectangle
// and of the plane.
[[nodiscard]] inline bool PointInFrontWithinApertureReach(const ApertureFrame& frame, const Vec3d& point,
                                                          float reach)
{
    const float distance = ApertureSignedDistance(frame, point);
    return distance >= -ApertureTolerance::PlaneSide && distance <= reach
        && InsideApertureRectangle(frame, ApertureCoordinates(frame, point), reach);
}

// Whether `point` lies across the rectangle, no farther than `depth` from the plane on either side.
[[nodiscard]] inline bool PointWithinApertureDepth(const ApertureFrame& frame, const Vec3d& point, float depth)
{
    return std::abs(ApertureSignedDistance(frame, point)) <= depth
        && InsideApertureRectangle(frame, ApertureCoordinates(frame, point));
}

// Whether `local` placed by `pose` reaches behind the plane through the rectangle:
// its section by the plane meets the rectangle, or, lying wholly behind the plane,
// its shadow along the normal does.
[[nodiscard]] bool PlacedBoxReachesThroughAperture(const ApertureFrame& frame, const Aabb3d& local,
                                                   const Transform3f& pose);
// A stretch of a segment, as fractions of it.
struct SegmentSpan
{
    float Enter = 0.0f;
    float Leave = 0.0f;
};

// The stretch of the segment from `from` to `to` inside the box BoxWithinApertureReach
// tests with the same `margin`; none when it misses or `margin` is negative.
[[nodiscard]] std::optional<SegmentSpan> SegmentWithinApertureReach(const ApertureFrame& frame, const Vec3d& from,
                                                                    const Vec3d& to, float margin);
// Whether the capsule's shadow along the normal meets the rectangle widened by
// `margin`, judged by the shadow's bounding box.
[[nodiscard]] bool CapsuleOverlapsApertureRectangle(const ApertureFrame& frame, const Vec3d& a, const Vec3d& b,
                                                    float radius, float margin);

enum class ApertureCrossingDirection : std::uint8_t
{
    FrontToBack,
    BackToFront,
};

struct ApertureCrossing
{
    float Fraction = 0.0f;
    Vec3d Point = Vec3d::Zero();
    Vec2d Coordinates{};
    ApertureCrossingDirection Direction = ApertureCrossingDirection::FrontToBack;
};

// Where a segment passes through the rectangle. The plane itself belongs to the
// front, so a segment that ends on the plane has not crossed and one that
// starts on it and goes behind crosses at fraction zero.
[[nodiscard]] std::optional<ApertureCrossing> CrossAperture(const ApertureFrame& frame, const Vec3d& from,
                                                            const Vec3d& to,
                                                            float edgeTolerance = ApertureTolerance::RectangleEdge);

// CrossAperture, keeping only a crossing from front to back.
[[nodiscard]] std::optional<ApertureCrossing> CrossApertureFromFront(
    const ApertureFrame& frame, const Vec3d& from, const Vec3d& to,
    float edgeTolerance = ApertureTolerance::RectangleEdge);

// The rigid transform carrying what goes behind `entry` to the same place in
// front of `exit`. Unit scale: a point maps with TransformPoint, a direction or
// a linear or angular velocity with Rotation.RotateVector, an orientation by
// composing Rotation on its left.
[[nodiscard]] Transform3f ApertureMapping(const ApertureFrame& entry, const ApertureFrame& exit);

// The same rectangle where a rigid mapping puts it.
[[nodiscard]] inline ApertureFrame CarriedAperture(const Transform3f& mapping, ApertureFrame frame)
{
    frame.Origin = mapping.TransformPoint(frame.Origin);
    frame.Normal = mapping.Rotation.RotateVector(frame.Normal);
    frame.Right = mapping.Rotation.RotateVector(frame.Right);
    frame.Up = mapping.Rotation.RotateVector(frame.Up);
    return frame;
}
