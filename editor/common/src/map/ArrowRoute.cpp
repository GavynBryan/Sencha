#include "map/ArrowRoute.h"

#include "map/BoxMapLayout.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
constexpr int kCurvePieces = 16;
// How far a curve runs on sideways before it turns, in map units.
constexpr float kLeastReach = 40.0f;
constexpr float kMostReach = 200.0f;

constexpr float kLoopHeight = 22.0f;
constexpr float kLoopWidth = 30.0f;
constexpr float kLoopInset = 14.0f;

// The part of `direction` it takes to leave `box` from a point inside it.
float TimeToLeave(const Rect2d& box, Vec2d inside, Vec2d direction)
{
    const auto along = [](float at, float step, float low, float high) {
        return step == 0.0f ? std::numeric_limits<float>::max() : ((step > 0.0f ? high : low) - at) / step;
    };
    return std::min(along(inside.X, direction.X, box.Min().X, box.Max().X),
                    along(inside.Y, direction.Y, box.Min().Y, box.Max().Y));
}
} // namespace

std::vector<Vec2d> RouteToPoint(Vec2d from, Vec2d to)
{
    const float reach = std::clamp(std::abs(to.X - from.X) * 0.5f, kLeastReach, kMostReach);
    const Vec2d out = from + Vec2d(reach, 0.0f);
    const Vec2d in = to - Vec2d(reach, 0.0f);
    std::vector<Vec2d> route;
    for (int i = 0; i <= kCurvePieces; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(kCurvePieces);
        const float u = 1.0f - t;
        route.push_back(from * (u * u * u) + out * (3.0f * u * u * t) + in * (3.0f * u * t * t) + to * (t * t * t));
    }
    return route;
}

std::vector<Vec2d> RouteToBox(Vec2d from, const Rect2d& to)
{
    return RouteToPoint(from, to.Min() + Vec2d(0.0f, MapBoxMetrics::kTitle * 0.5f));
}

std::vector<Vec2d> RouteBetweenBoxes(const Rect2d& from, const Rect2d& to, float aside)
{
    const Vec2d middles = to.Center() - from.Center();
    const float length = middles.Magnitude();
    if (length <= 0.0f)
        return RouteBackToBox(from, aside);
    // Never past the smaller side, so the line still starts and ends inside both.
    const float room = std::min({ from.Width(), from.Height(), to.Width(), to.Height() }) * 0.4f;
    const Vec2d shift = Vec2d(-middles.Y, middles.X) * (std::clamp(aside, -room, room) / length);
    const Vec2d start = from.Center() + shift;
    const Vec2d end = to.Center() + shift;
    const float leaves = TimeToLeave(from, start, middles);
    const float enters = TimeToLeave(to, end, middles * -1.0f);
    // Boxes that lie on each other have no gap to cross.
    if (leaves + enters >= 1.0f)
        return { start, end };
    return { start + middles * leaves, end - middles * enters };
}

std::vector<Vec2d> RouteBackToBox(const Rect2d& box, float aside)
{
    const float right = box.Max().X - kLoopInset - std::abs(aside);
    const float left = right - kLoopWidth;
    const float top = box.Min().Y;
    const float over = top - kLoopHeight - std::abs(aside);
    return { { left, top }, { left, over }, { right, over }, { right, top } };
}

Vec2d PointAlongRoute(std::span<const Vec2d> route, float fraction)
{
    if (route.empty())
        return {};
    float left = 0.0f;
    for (std::size_t i = 1; i < route.size(); ++i)
        left += (route[i] - route[i - 1]).Magnitude();
    left *= fraction;
    for (std::size_t i = 1; i < route.size(); ++i)
    {
        const Vec2d piece = route[i] - route[i - 1];
        const float length = piece.Magnitude();
        if (length > 0.0f && left <= length)
            return route[i - 1] + piece * (left / length);
        left -= length;
    }
    return route.back();
}
