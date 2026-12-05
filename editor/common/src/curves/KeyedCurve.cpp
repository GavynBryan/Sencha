#include "curves/KeyedCurve.h"

#include <cmath>
#include <limits>

Vec2d CurvePointOf(const CurveFrame& frame, float at, float value)
{
    const float span = frame.High - frame.Low;
    const float up = span > 0.0f ? (value - frame.Low) / span : 0.0f;
    return { frame.Region.Min().X + at * frame.Region.Width(), frame.Region.Max().Y - up * frame.Region.Height() };
}

CurveKey CurveKeyAt(const CurveFrame& frame, Vec2d point)
{
    const float width = std::max(1.0f, frame.Region.Width());
    const float height = std::max(1.0f, frame.Region.Height());
    const float across = std::clamp((point.X - frame.Region.Min().X) / width, 0.0f, 1.0f);
    const float up = std::clamp((frame.Region.Max().Y - point.Y) / height, 0.0f, 1.0f);
    return { across, frame.Low + up * (frame.High - frame.Low) };
}

std::optional<std::size_t> CurveKeyNear(std::span<const CurveKey> keys, const CurveFrame& frame, Vec2d point,
                                        float radius)
{
    std::optional<std::size_t> nearest;
    float best = radius * radius;
    for (std::size_t index = 0; index < keys.size(); ++index)
    {
        const float distance = (CurvePointOf(frame, keys[index].At, keys[index].Value) - point).SqrMagnitude();
        if (distance <= best)
        {
            best = distance;
            nearest = index;
        }
    }
    return nearest;
}

std::optional<std::size_t> ColorStopNear(std::span<const ColorStop> stops, const CurveFrame& frame, Vec2d point,
                                         float radius)
{
    if (point.Y < frame.Region.Min().Y - radius || point.Y > frame.Region.Max().Y + radius)
        return std::nullopt;
    std::optional<std::size_t> nearest;
    float best = radius;
    for (std::size_t index = 0; index < stops.size(); ++index)
    {
        const float distance = std::fabs(frame.Region.Min().X + stops[index].At * frame.Region.Width() - point.X);
        if (distance <= best)
        {
            best = distance;
            nearest = index;
        }
    }
    return nearest;
}

std::vector<Rect2d> StackCurveRegions(const Rect2d& area, std::size_t count, float gap)
{
    std::vector<Rect2d> regions;
    if (count == 0)
        return regions;
    const float height = std::max(0.0f, (area.Height() - gap * static_cast<float>(count - 1)) / static_cast<float>(count));
    for (std::size_t index = 0; index < count; ++index)
        regions.emplace_back(Vec2d(area.Min().X, area.Min().Y + static_cast<float>(index) * (height + gap)),
                             Vec2d(area.Width(), height));
    return regions;
}

void MoveCurveKey(std::vector<CurveKey>& keys, std::size_t index, CurveKey target, float low, float high)
{
    if (index >= keys.size())
        return;
    MoveKey(keys, index, target.At);
    keys[index].Value = std::clamp(target.Value, low, std::max(low, high));
}
