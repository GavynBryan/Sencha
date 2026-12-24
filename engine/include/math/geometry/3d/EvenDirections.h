#pragma once

#include <math/Vec.h>

#include <cstdint>
#include <vector>

// Unit directions spread evenly over the sphere, the same ones every time.
[[nodiscard]] std::vector<Vec3d> EvenDirections(std::uint32_t count);
