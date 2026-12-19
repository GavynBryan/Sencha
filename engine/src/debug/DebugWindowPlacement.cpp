#include <debug/DebugWindowPlacement.h>

#include <math/geometry/2d/RectPlacement.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace
{
constexpr float kSearchStep = 16.0f;
// A little more than a title bar is high, so a window this far from another's
// corner leaves its title bar showing.
constexpr float kCascadeStep = 24.0f;

bool IsNearACornerOf(const Rect2d& window, std::span<const Rect2d> taken)
{
	return std::ranges::any_of(taken, [&](const Rect2d& other) {
		const Vec2d apart = window.Position - other.Position;
		return std::abs(apart.X) < kCascadeStep && std::abs(apart.Y) < kCascadeStep;
	});
}

// Down and right from `start` until no taken window's corner is near. `start` itself
// if the area ends before that.
Rect2d Cascade(const Rect2d& start, std::span<const Rect2d> taken, const Rect2d& area)
{
	// A taken corner is near at most two neighbouring steps.
	const std::size_t mostSteps = taken.size() * 2;
	for (std::size_t steps = 0; steps <= mostSteps; ++steps)
	{
		const float distance = kCascadeStep * static_cast<float>(steps);
		const Vec2d offset = ClampOffsetInside(Vec2d(distance, distance), start, area);
		const Rect2d candidate(start.Position + offset, start.Size);
		if (!IsNearACornerOf(candidate, taken))
			return candidate;
	}
	return start;
}
}

Rect2d FindDebugWindowRect(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& area)
{
	const Rect2d fitted = FitInside(home, area);
	const Rect2d freeOrFitted = FindFreePlace(fitted, taken, area, kSearchStep);
	return Cascade(freeOrFitted, taken, area);
}

Rect2d FitInside(const Rect2d& window, const Rect2d& area)
{
	const Vec2d size(std::min(window.Width(), area.Width()), std::min(window.Height(), area.Height()));
	return MovedInside(Rect2d(window.Position, size), area);
}
