#pragma once

#include <math/geometry/2d/Rect2d.h>

#include <span>

struct DebugWindowSpacing
{
	// Left between windows that stand side by side.
	float Gap = 0.0f;
	// How far down and right of another's corner a window opens when it has to cover it.
	// More than the height of a title bar, so that the other's still shows.
	float CascadeStep = 0.0f;
};

// Where a debug window opens: at `home` if `taken` leaves that free, else at the
// nearest free place, else over other windows.
[[nodiscard]] Rect2d FindDebugWindowRect(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& area,
                                         const DebugWindowSpacing& spacing);

// `window` made small enough for `area`, then moved as little as puts it inside.
[[nodiscard]] Rect2d FitInside(const Rect2d& window, const Rect2d& area);
