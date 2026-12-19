#include <debug/DebugWindowPlacement.h>

#include <math/geometry/2d/RectPlacement.h>

#include <algorithm>
#include <cstddef>

namespace
{
constexpr float kSearchStep = 16.0f;
// A little more than a title bar is high.
constexpr float kCascadeStep = 24.0f;

bool SharesCorner(const Rect2d& window, std::span<const Rect2d> taken)
{
	return std::ranges::any_of(taken, [&](const Rect2d& other) { return other.Position == window.Position; });
}

// Down and right from `start` until no taken window has the same corner.
Rect2d Cascade(const Rect2d& start, std::span<const Rect2d> taken, const Rect2d& screen)
{
	// One more place than there are windows to be in the way.
	for (std::size_t steps = 0; steps <= taken.size(); ++steps)
	{
		const float distance = kCascadeStep * static_cast<float>(steps);
		const Vec2d offset = KeepInside(Vec2d(distance, distance), start, screen);
		const Rect2d candidate(start.Position + offset, start.Size);
		if (!SharesCorner(candidate, taken))
			return candidate;
	}
	return start;
}
}

Rect2d FindDebugWindowPlace(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& screen)
{
	// A free place shares no corner, so the cascade leaves it alone.
	return Cascade(FindSpace(FitOnScreen(home, screen), taken, screen, kSearchStep), taken, screen);
}

Rect2d FitOnScreen(const Rect2d& window, const Rect2d& screen)
{
	const Vec2d size(std::min(window.Width(), screen.Width()), std::min(window.Height(), screen.Height()));
	return MovedInside(Rect2d(window.Position, size), screen);
}
