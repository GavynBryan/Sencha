#pragma once

#include <math/Vec.h>

#include <algorithm>

// The segment [a, b] in any dimension and scalar.

// Where along [a, b] the point closest to `point` lies, as t in [0, 1] from a
// to b; 0 when the segment has no length.
template <int N, typename T>
[[nodiscard]] constexpr T SegmentClosestT(const Vec<N, T>& point, const Vec<N, T>& a, const Vec<N, T>& b)
{
	const Vec<N, T> ab = b - a;
	const T lengthSquared = ab.SqrMagnitude();
	if (lengthSquared <= T(0))
		return T(0);
	return std::clamp((point - a).Dot(ab) / lengthSquared, T(0), T(1));
}

// The squared distance from `point` to the nearest point of [a, b].
template <int N, typename T>
[[nodiscard]] constexpr T SqrDistanceToSegment(const Vec<N, T>& point, const Vec<N, T>& a, const Vec<N, T>& b)
{
	return (point - (a + (b - a) * SegmentClosestT(point, a, b))).SqrMagnitude();
}
