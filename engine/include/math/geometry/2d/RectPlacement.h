#pragma once

#include <math/Vec.h>
#include <math/geometry/2d/Rect2d.h>

#include <span>

// `home`, first moved inside `bounds`, if nothing in `taken` overlaps it there.
// Else the nearest free place on a grid of `step` from the bounds' corner. Else
// home all the same. With a step of zero or less no grid is searched.
[[nodiscard]] Rect2d FindFreePlace(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& bounds, float step);

// `offset`, limited so that `rect` moved by it stays inside `bounds`. One larger
// than the bounds is lined up with their top left instead.
[[nodiscard]] Vec2d ClampOffsetInside(Vec2d offset, const Rect2d& rect, const Rect2d& bounds);

// `rect` moved as little as puts it inside `bounds`. One larger than the bounds is
// lined up with their top left.
[[nodiscard]] Rect2d MovedInside(const Rect2d& rect, const Rect2d& bounds);
