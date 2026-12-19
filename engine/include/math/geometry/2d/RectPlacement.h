#pragma once

#include <math/Vec.h>
#include <math/geometry/2d/Rect2d.h>

#include <span>

// Where a rectangle the size of `home` fits: at `home` when nothing in `taken`
// overlaps it, else at the free place nearest home on a `step` grid inside
// `bounds`, else at home over whatever is there. A step of zero or less has no
// grid to search.
[[nodiscard]] Rect2d FindSpace(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& bounds, float step);

// The offset nearest `offset` that keeps `placed` moved by it inside `bounds`.
// A rectangle larger than the bounds keeps its top left edge inside them.
[[nodiscard]] Vec2d KeepInside(Vec2d offset, const Rect2d& placed, const Rect2d& bounds);

// `rect` moved as little as puts it inside `bounds`, by the same rule.
[[nodiscard]] Rect2d MovedInside(const Rect2d& rect, const Rect2d& bounds);
