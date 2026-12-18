#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cmath>

// Whether the cone from `apex` about the unit `axis`, out to the half angle whose cosine is
// `cosHalfAngle` and without end, meets the sphere.
[[nodiscard]] inline bool ConeReachesSphere(const Vec3d& apex, const Vec3d& axis, float cosHalfAngle,
                                            const Vec3d& centre, float radius)
{
    const Vec3d toCentre = centre - apex;
    const float distance = toCentre.Magnitude();
    if (distance <= radius)
        return true;
    const float axisAngle = std::acos(std::clamp(toCentre.Dot(axis) / distance, -1.0f, 1.0f));
    const float halfAngle = std::acos(std::clamp(cosHalfAngle, -1.0f, 1.0f));
    return axisAngle < halfAngle + std::asin(radius / distance);
}
