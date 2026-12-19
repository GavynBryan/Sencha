#pragma once

#include <math/geometry/2d/Rect2d.h>

#include <span>

// Where a debug window opens: at `home`, or the nearest place `taken` leaves
// free. With no free place it overlaps, but never with its corner on another's,
// so that every title bar shows.
[[nodiscard]] Rect2d FindDebugWindowPlace(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& screen);

// `window` made small enough for `screen` and moved inside it.
[[nodiscard]] Rect2d FitOnScreen(const Rect2d& window, const Rect2d& screen);
