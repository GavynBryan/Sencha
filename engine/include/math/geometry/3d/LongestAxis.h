#pragma once

#include <math/Vec.h>

#include <span>

// The unit direction the points are spread furthest along, about their mean, the same for the same points every time.
// Up when they are not spread at all.
[[nodiscard]] Vec3d LongestAxisOf(std::span<const Vec3d> points);
