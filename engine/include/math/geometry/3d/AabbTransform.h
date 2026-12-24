#pragma once

#include <math/Mat.h>
#include <math/geometry/3d/Aabb3d.h>

// Separate from Aabb3d.h on purpose. That header is included nearly everywhere
// and deliberately depends on Vec alone; pulling Mat.h into it puts the Mat
// class template in scope for every one of those translation units, which is
// enough to make an unrelated local helper named Mat ambiguous.

// The axis-aligned bounds of `local` after `world` is applied: exactly those of its eight
// transformed corners. Every renderable's world bounds come from here, so culling cannot
// disagree with itself about where an object is.
[[nodiscard]] Aabb3d TransformAabb(const Aabb3d& local, const Mat4& world);
