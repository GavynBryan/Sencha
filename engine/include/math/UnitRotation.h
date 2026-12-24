#pragma once

#include <math/Quat.h>

#include <cmath>

// Whether it is unit length but for rounding. Normalizing leaves a squared length this near to one, and normalizing that
// again would move its last bits.
[[nodiscard]] inline bool IsUnitLength(const Quatf& rotation)
{
    return std::abs(rotation.LengthSquared() - 1.0f) <= 1.0e-6f;
}

// `rotation` to the bit where it is unit length, and otherwise normalized: one that arrived over a network is rounded.
// The identity where it has no length.
[[nodiscard]] inline Quatf UnitRotation(const Quatf& rotation)
{
    if (IsUnitLength(rotation))
        return rotation;
    const double x = rotation.X, y = rotation.Y, z = rotation.Z, w = rotation.W;
    const double length = std::sqrt(x * x + y * y + z * z + w * w);
    if (!(length > 0.0))
        return Quatf::Identity();
    return Quatf{ static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length),
                  static_cast<float>(w / length) };
}
