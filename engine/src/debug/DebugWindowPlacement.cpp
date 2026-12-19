#include <debug/DebugWindowPlacement.h>

#include <math/geometry/2d/RectPlacement.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace
{
constexpr float kSearchStep = 16.0f;

std::vector<Rect2d> WithGapAround(std::span<const Rect2d> rects, float gap)
{
	std::vector<Rect2d> grown;
	grown.reserve(rects.size());
	for (const Rect2d& rect : rects)
		grown.push_back(Rect2d(rect.Position - Vec2d(gap, gap), rect.Size + Vec2d(gap, gap) * 2.0f));
	return grown;
}

bool IsNearACornerOf(const Rect2d& window, std::span<const Rect2d> taken, float cascadeStep)
{
	return std::ranges::any_of(taken, [&](const Rect2d& other) {
		const Vec2d apart = window.Position - other.Position;
		return std::abs(apart.X) < cascadeStep && std::abs(apart.Y) < cascadeStep;
	});
}

// Down and right from `start` until no taken window's corner is near. `start` itself
// if the area ends before that.
Rect2d Cascade(const Rect2d& start, std::span<const Rect2d> taken, const Rect2d& area, float cascadeStep)
{
	// A taken corner is near at most two neighbouring steps.
	const std::size_t mostSteps = taken.size() * 2;
	for (std::size_t steps = 0; steps <= mostSteps; ++steps)
	{
		const float distance = cascadeStep * static_cast<float>(steps);
		const Vec2d offset = ClampOffsetInside(Vec2d(distance, distance), start, area);
		const Rect2d candidate(start.Position + offset, start.Size);
		if (!IsNearACornerOf(candidate, taken, cascadeStep))
			return candidate;
	}
	return start;
}
}

Rect2d FindDebugWindowRect(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& area,
                           const DebugWindowSpacing& spacing)
{
	const Rect2d fitted = FitInside(home, area);
	const Rect2d freeOrFitted = FindFreePlace(fitted, WithGapAround(taken, spacing.Gap), area, kSearchStep);
	return Cascade(freeOrFitted, taken, area, spacing.CascadeStep);
}

Rect2d FitInside(const Rect2d& window, const Rect2d& area)
{
	const Vec2d size(std::min(window.Width(), area.Width()), std::min(window.Height(), area.Height()));
	return MovedInside(Rect2d(window.Position, size), area);
}
