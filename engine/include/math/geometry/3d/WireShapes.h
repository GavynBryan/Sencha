#pragma once

#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/AabbCorners.h>
#include <math/geometry/3d/SwingTwist.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

// Shapes as line segments, given one at a time to `emit(from, to)`, so that every kind of line list is drawn with
// the same ones.

// Zero radians along `Zero` and a quarter turn along `Quarter`, both unit length.
struct WireCircle
{
    Vec3d Centre;
    Vec3d Zero;
    Vec3d Quarter;
    float Radius = 0.0f;
};

inline constexpr int kWireCircleSegments = 32;

// Round `circle` from `from` to `to`, in radians.
template <typename Emit>
void EmitArc(const WireCircle& circle, float from, float to, int segmentsPerTurn, const Emit& emit)
{
    const auto at = [&](float radians) {
        return circle.Centre + (circle.Zero * std::cos(radians) + circle.Quarter * std::sin(radians)) * circle.Radius;
    };
    const float turns = (to - from) / (2.0f * std::numbers::pi_v<float>);
    const int steps = std::max(2, static_cast<int>(std::ceil(static_cast<float>(segmentsPerTurn) * turns)));
    Vec3d last = at(from);
    for (int i = 1; i <= steps; ++i)
    {
        const Vec3d next = at(from + (to - from) * static_cast<float>(i) / static_cast<float>(steps));
        emit(last, next);
        last = next;
    }
}

// How far an axis may lean, each lean as far from the apex as the next. `Toward` is square to `Axis`, both unit length.
struct WireCone
{
    Vec3d Apex;
    Vec3d Axis;
    Vec3d Toward;
    SwingLimit Limit;
    float Length = 0.0f;

    [[nodiscard]] Vec3d At(const AxisLean& lean) const { return Apex + Leant(Axis, Toward, lean) * Length; }
};

inline constexpr int kWireConeSegments = 64;

template <typename Emit>
void EmitConeRim(const WireCone& cone, const Emit& emit)
{
    constexpr float step = 2.0f * std::numbers::pi_v<float> / static_cast<float>(kWireConeSegments);
    Vec3d last = cone.At(LeanOnRim(cone.Limit, 0.0f));
    for (int i = 1; i <= kWireConeSegments; ++i)
    {
        const Vec3d next = cone.At(LeanOnRim(cone.Limit, step * static_cast<float>(i)));
        emit(last, next);
        last = next;
    }
}

// The twelve edges between corners in the order CornersOf gives them.
template <typename Emit>
void EmitEdgesBetween(const std::array<Vec3d, 8>& corners, const Emit& emit)
{
    for (std::size_t from = 0; from < corners.size(); ++from)
        for (const std::size_t axis : { 1u, 2u, 4u })
            if ((from & axis) == 0)
                emit(corners[from], corners[from | axis]);
}

template <typename Emit>
void EmitBoxEdges(const Vec3d& centre, const Quatf& turn, const Vec3d& half, const Emit& emit)
{
    std::array<Vec3d, 8> corners = CornersOf(Aabb3d(-half, half));
    for (Vec3d& corner : corners)
        corner = centre + turn.RotateVector(corner);
    EmitEdgesBetween(corners, emit);
}

// A capsule along the up of `turn`, its caps' centres `halfHeight` from `centre`; with no height, a sphere as three
// great circles.
template <typename Emit>
void EmitCapsuleEdges(const Vec3d& centre, const Quatf& turn, float radius, float halfHeight, int segmentsPerTurn,
                      const Emit& emit)
{
    constexpr float halfTurn = std::numbers::pi_v<float>;
    const Vec3d x = turn.RotateVector(Vec3d(1.0f, 0.0f, 0.0f));
    const Vec3d up = turn.RotateVector(Vec3d(0.0f, 1.0f, 0.0f));
    const Vec3d z = turn.RotateVector(Vec3d(0.0f, 0.0f, 1.0f));
    const Vec3d top = centre + up * halfHeight;
    const Vec3d bottom = centre - up * halfHeight;

    EmitArc({ top, x, z, radius }, 0.0f, 2.0f * halfTurn, segmentsPerTurn, emit);
    for (const Vec3d& side : { x, z })
    {
        EmitArc({ top, side, up, radius }, 0.0f, halfTurn, segmentsPerTurn, emit);
        EmitArc({ bottom, side, up, radius }, halfTurn, 2.0f * halfTurn, segmentsPerTurn, emit);
    }
    if (halfHeight <= 0.0f)
        return;
    EmitArc({ bottom, x, z, radius }, 0.0f, 2.0f * halfTurn, segmentsPerTurn, emit);
    for (const Vec3d& side : { x, -x, z, -z })
        emit(top + side * radius, bottom + side * radius);
}
