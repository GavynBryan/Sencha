#pragma once

#include <math/Quat.h>
#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

// How much of a turn is about the unit `axis`, in radians from minus half a turn to half a turn.
[[nodiscard]] inline float TwistAbout(const Quatf& turn, const Vec3d& axis)
{
    const float twist = 2.0f * std::atan2(Vec3d(turn.X, turn.Y, turn.Z).Dot(axis), turn.W);
    return std::remainder(twist, 2.0f * std::numbers::pi_v<float>);
}

// How far an axis leans from where it was, in radians from none to half a turn, and which way: round the axis from a
// direction square to it.
struct AxisLean
{
    float Angle = 0.0f;
    float Way = 0.0f;
};

// The lean that points the unit `axis` along the unit `leant`. `toward` is of unit length and square to it, and is the way
// that counts as zero.
[[nodiscard]] inline AxisLean LeanTo(const Vec3d& leant, const Vec3d& axis, const Vec3d& toward)
{
    const float ahead = leant.Dot(toward);
    const float aside = leant.Dot(axis.Cross(toward));
    return { .Angle = std::atan2(std::hypot(ahead, aside), leant.Dot(axis)), .Way = std::atan2(aside, ahead) };
}

[[nodiscard]] inline AxisLean LeanOf(const Quatf& turn, const Vec3d& axis, const Vec3d& toward)
{
    return LeanTo(turn.RotateVector(axis), axis, toward);
}

// Where the unit `axis` points once it leans so.
[[nodiscard]] inline Vec3d Leant(const Vec3d& axis, const Vec3d& toward, const AxisLean& lean)
{
    const Vec3d way = toward * std::cos(lean.Way) + axis.Cross(toward) * std::sin(lean.Way);
    return axis * std::cos(lean.Angle) + way * std::sin(lean.Angle);
}

// How far an axis may lean: an oval cone, `Toward` one way and back and `Across` square to it, each in radians from none
// to half a turn. Leans laid out by the sines of half their angles (HalfSinesOf) make an ellipse of it, which is what the
// physics backend holds a joint to.
struct SwingLimit
{
    float Toward = 0.0f;
    float Across = 0.0f;
};

// One of a cone's two widths.
enum class ConeWidth
{
    Toward,
    Across,
};

[[nodiscard]] inline float WidthOf(const SwingLimit& limit, ConeWidth width)
{
    return width == ConeWidth::Toward ? limit.Toward : limit.Across;
}

// A lean as a point of the plane a SwingLimit is an ellipse in: half a turn any way is on the unit circle.
[[nodiscard]] inline Vec2d HalfSinesOf(const AxisLean& lean)
{
    return Vec2d(std::cos(lean.Way), std::sin(lean.Way)) * std::sin(lean.Angle * 0.5f);
}

[[nodiscard]] inline AxisLean LeanAtHalfSines(const Vec2d& at)
{
    return { .Angle = 2.0f * std::asin(std::min(at.Magnitude(), 1.0f)), .Way = std::atan2(at.Y, at.X) };
}

// The ellipse's half widths. A width of nothing still leaves the other its own way, which no angle is exactly.
[[nodiscard]] inline Vec2d HalfSinesOf(const SwingLimit& limit)
{
    constexpr float kLeast = 1.0e-4f;
    return { std::max(std::sin(limit.Toward * 0.5f), kLeast), std::max(std::sin(limit.Across * 0.5f), kLeast) };
}

// The furthest it lets an axis lean `way`.
[[nodiscard]] inline float MostLean(const SwingLimit& limit, float way)
{
    const Vec2d half = HalfSinesOf(limit);
    const float reach = half.X * half.Y / std::hypot(half.Y * std::cos(way), half.X * std::sin(way));
    return 2.0f * std::asin(std::min(reach, 1.0f));
}

// The lean on its rim `round` the way about it, in radians, evenly spread however narrow it is.
[[nodiscard]] inline AxisLean LeanOnRim(const SwingLimit& limit, float round)
{
    const Vec2d half = HalfSinesOf(limit);
    return LeanAtHalfSines({ half.X * std::cos(round), half.Y * std::sin(round) });
}

// The least `Across` with which a cone this wide `toward` allows the lean. Endless where none does.
[[nodiscard]] inline float LeastAcross(float toward, const AxisLean& lean)
{
    const Vec2d at = HalfSinesOf(lean);
    const float share = at.X / HalfSinesOf(SwingLimit{ .Toward = toward }).X;
    const float across = share * share < 1.0f ? std::abs(at.Y) / std::sqrt(1.0f - share * share) : 2.0f;
    return across <= 1.0f ? 2.0f * std::asin(across) : std::numeric_limits<float>::infinity();
}
