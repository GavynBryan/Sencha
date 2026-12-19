#include <math/geometry/2d/RectPlacement.h>

#include <algorithm>
#include <limits>

namespace
{
bool IsFree(const Rect2d& rect, std::span<const Rect2d> taken)
{
	return std::ranges::none_of(taken, [&](const Rect2d& other) { return rect.Overlaps(other); });
}

float ClampOffsetOnAxis(float offset, float rectMin, float rectMax, float boundsMin, float boundsMax)
{
	const bool fits = rectMax - rectMin <= boundsMax - boundsMin;
	if (!fits)
		return boundsMin - rectMin;
	return std::clamp(offset, boundsMin - rectMin, boundsMax - rectMax);
}
}

Rect2d FindFreePlace(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& bounds, float step)
{
	const Rect2d start = MovedInside(home, bounds);
	if (step <= 0.0f || IsFree(start, taken))
		return start;
	Rect2d best = start;
	float bestDistance = std::numeric_limits<float>::max();
	for (float y = bounds.Min().Y; y + home.Height() <= bounds.Max().Y; y += step)
		for (float x = bounds.Min().X; x + home.Width() <= bounds.Max().X; x += step)
		{
			const Rect2d candidate(Vec2d(x, y), home.Size);
			const float distance = (candidate.Position - start.Position).Magnitude();
			if (distance < bestDistance && IsFree(candidate, taken))
			{
				best = candidate;
				bestDistance = distance;
			}
		}
	return best;
}

Vec2d ClampOffsetInside(Vec2d offset, const Rect2d& rect, const Rect2d& bounds)
{
	return Vec2d(ClampOffsetOnAxis(offset.X, rect.Min().X, rect.Max().X, bounds.Min().X, bounds.Max().X),
	             ClampOffsetOnAxis(offset.Y, rect.Min().Y, rect.Max().Y, bounds.Min().Y, bounds.Max().Y));
}

Rect2d MovedInside(const Rect2d& rect, const Rect2d& bounds)
{
	return Rect2d(rect.Position + ClampOffsetInside(Vec2d(), rect, bounds), rect.Size);
}
