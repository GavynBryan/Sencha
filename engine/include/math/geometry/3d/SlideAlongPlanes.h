#pragma once

#include <math/Vec.h>

#include <span>

// What is left of `motion` where planes hold it back: the nearest to it that goes into none of them, whatever their
// order. Each normal is unit length and faces away from what holds. Zero in a corner that stops it altogether.
[[nodiscard]] Vec3d SlideAlongPlanes(const Vec3d& motion, std::span<const Vec3d> normals);
