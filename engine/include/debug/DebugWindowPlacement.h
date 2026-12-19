#pragma once

#include <math/geometry/2d/Rect2d.h>

#include <span>

// Where a debug window opens: at `home` if `taken` leaves that free, else at the
// nearest free place. If none is free it covers other windows, `cascadeStep` down and
// right of their corners. A step higher than a title bar leaves theirs showing.
[[nodiscard]] Rect2d FindDebugWindowRect(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& area,
                                         float cascadeStep);

// `window` made small enough for `area`, then moved as little as puts it inside.
[[nodiscard]] Rect2d FitInside(const Rect2d& window, const Rect2d& area);
