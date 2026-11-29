#include <math/geometry/3d/ConeScatter.h>

#include <core/hash/SplitMix64.h>

#include <algorithm>
#include <cmath>
#include <numbers>

Vec3d ScatterInCone(const Vec3d& direction, float halfAngleDegrees, std::uint64_t seed)
{
	if (halfAngleDegrees <= 0.0f)
		return direction;
	constexpr float pi = std::numbers::pi_v<float>;
	auto next = [&seed]() { return static_cast<float>(SplitMix64(seed) >> 40) * (1.0f / 16777216.0f); };
	const float maxAngle = std::min(halfAngleDegrees, 90.0f) * (pi / 180.0f);
	const float u = next();
	const float v = next();
	return DirectionInCap(direction, std::cos(maxAngle), u, v);
}

Vec3d DirectionInCap(const Vec3d& axis, float cosEdge, float u, float v)
{
	constexpr float pi = std::numbers::pi_v<float>;
	// Uniform over the cap: cos(theta) uniform between the edge and one.
	const float cosTheta = 1.0f - u * (1.0f - cosEdge);
	const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
	const float phi = v * 2.0f * pi;
	Vec3d right = axis.Cross(Vec3d::Up());
	right = right.SqrMagnitude() < 1.0e-6f ? Vec3d::Right() : right.Normalized();
	const Vec3d up = right.Cross(axis).Normalized();
	return (axis * cosTheta + right * (std::cos(phi) * sinTheta) + up * (std::sin(phi) * sinTheta)).Normalized();
}
