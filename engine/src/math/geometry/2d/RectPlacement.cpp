#include <math/geometry/2d/RectPlacement.h>

#include <algorithm>
#include <limits>

namespace
{
// Rect2d::Intersects also counts two that only share an edge.
bool Overlaps(const Rect2d& a, const Rect2d& b)
{
	return a.Min().X < b.Max().X && b.Min().X < a.Max().X && a.Min().Y < b.Max().Y && b.Min().Y < a.Max().Y;
}

bool IsFree(const Rect2d& rect, std::span<const Rect2d> taken)
{
	return std::ranges::none_of(taken, [&](const Rect2d& other) { return Overlaps(rect, other); });
}

float KeepAxisInside(float offset, float min, float max, float boundsMin, float boundsMax)
{
	if (max - min > boundsMax - boundsMin)
		return boundsMin - min;
	return std::clamp(offset, boundsMin - min, boundsMax - max);
}
}

Rect2d FindSpace(const Rect2d& home, std::span<const Rect2d> taken, const Rect2d& bounds, float step)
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

Vec2d KeepInside(Vec2d offset, const Rect2d& placed, const Rect2d& bounds)
{
	return Vec2d(KeepAxisInside(offset.X, placed.Min().X, placed.Max().X, bounds.Min().X, bounds.Max().X),
	             KeepAxisInside(offset.Y, placed.Min().Y, placed.Max().Y, bounds.Min().Y, bounds.Max().Y));
}

Rect2d MovedInside(const Rect2d& rect, const Rect2d& bounds)
{
	return Rect2d(rect.Position + KeepInside(Vec2d(), rect, bounds), rect.Size);
}
