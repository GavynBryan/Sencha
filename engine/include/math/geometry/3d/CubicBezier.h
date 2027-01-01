#pragma once

#include <math/Vec.h>

// A curve from P0 to P3 that leaves towards P1 and arrives from P2. It stays within the hull of the four.
struct CubicBezier
{
    Vec3d P0 = Vec3d::Zero();
    Vec3d P1 = Vec3d::Zero();
    Vec3d P2 = Vec3d::Zero();
    Vec3d P3 = Vec3d::Zero();

    // The curve that leaves `from` towards `bend` and arrives at `to` from there; a straight line when the three are on one.
    [[nodiscard]] static CubicBezier Bent(const Vec3d& from, const Vec3d& bend, const Vec3d& to)
    {
        constexpr float share = 2.0f / 3.0f;
        return { .P0 = from, .P1 = from + (bend - from) * share, .P2 = to + (bend - to) * share, .P3 = to };
    }

    // `t` runs from 0 to 1, and not evenly along its length.
    [[nodiscard]] Vec3d PointAt(float t) const
    {
        const float s = 1.0f - t;
        return P0 * (s * s * s) + P1 * (3.0f * s * s * t) + P2 * (3.0f * s * t * t) + P3 * (t * t * t);
    }

    // How fast PointAt moves with `t`: along the curve, and zero where two ends of it stand on one point.
    [[nodiscard]] Vec3d VelocityAt(float t) const
    {
        const float s = 1.0f - t;
        return (P1 - P0) * (3.0f * s * s) + (P2 - P1) * (6.0f * s * t) + (P3 - P2) * (3.0f * t * t);
    }
};
