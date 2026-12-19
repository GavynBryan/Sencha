#pragma once

#include <math/geometry/2d/Rect2d.h>

#include <span>

// Where a debug window opens: at `home` if `taken` leaves that free, else at the
// nearest free place. If none is free it covers other windows, a step down and
// right of their corners so that their title bars show.
[[nodiscard]] Rect2d FindDebugWindowRect(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& area);

// `window` made small enough for `area`, then moved as little as puts it inside.
[[nodiscard]] Rect2d FitInside(const Rect2d& window, const Rect2d& area);
