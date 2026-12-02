#pragma once

#include <cstdint>

#include <math/Vec.h>

// Scatters a unit `direction` uniformly over the cone of `halfAngleDegrees`
// around it, from `seed` alone, so every machine given the seed scatters it the
// same way. The cone stops at a right angle; zero or less is the direction
// itself. What a projectile's spread and a hitscan's both mean.
[[nodiscard]] Vec3d ScatterInCone(const Vec3d& direction, float halfAngleDegrees, std::uint64_t seed);

// The unit direction two uniform draws in [0, 1) pick on the spherical cap
// around unit `axis` whose edge is at cosine `cosEdge`, uniform over the cap's
// area. A `cosEdge` of -1 is the whole sphere.
[[nodiscard]] Vec3d DirectionInCap(const Vec3d& axis, float cosEdge, float u, float v);
