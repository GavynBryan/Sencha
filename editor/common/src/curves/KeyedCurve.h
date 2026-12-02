#pragma once

#include <math/Vec.h>
#include <math/geometry/2d/Rect2d.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

// A curve over a unit span authored as keys, and the edits a view makes to it:
// keys in order, kCurveKeyGap apart, on the span. Between keys a curve is its
// owner's to evaluate (docs/editor/curve-editing.md).
inline constexpr float kCurveKeyGap = 0.001f;

struct CurveKey
{
    float At = 0.0f;
    float Value = 0.0f;

    friend bool operator==(const CurveKey&, const CurveKey&) = default;
};

struct ColorStop
{
    float At = 0.0f;
    Vec3d Color = Vec3d::One();

    friend bool operator==(const ColorStop&, const ColorStop&) = default;
};

// Where a curve is drawn, in window pixels, and the values it spans from its
// bottom edge to its top.
struct CurveFrame
{
    Rect2d Region;
    float Low = 0.0f;
    float High = 1.0f;
};

[[nodiscard]] Vec2d CurvePointOf(const CurveFrame& frame, float at, float value);
// The place and value under a window point, held to the span and the frame's values.
[[nodiscard]] CurveKey CurveKeyAt(const CurveFrame& frame, Vec2d point);

// The key nearest `point` within `radius` pixels.
[[nodiscard]] std::optional<std::size_t> CurveKeyNear(std::span<const CurveKey> keys, const CurveFrame& frame,
                                                      Vec2d point, float radius);
// The stop nearest `point` across, within `radius` pixels, for a point over the frame.
[[nodiscard]] std::optional<std::size_t> ColorStopNear(std::span<const ColorStop> stops, const CurveFrame& frame,
                                                       Vec2d point, float radius);

// `count` frames stacked down `area`, `gap` pixels apart, the same height each.
[[nodiscard]] std::vector<Rect2d> StackCurveRegions(const Rect2d& area, std::size_t count, float gap);

// Where key `index` may sit: on the span, at least kCurveKeyGap from its neighbours.
template <typename Key>
[[nodiscard]] float HeldPlace(std::span<const Key> keys, std::size_t index, float at)
{
    const float low = index == 0 ? 0.0f : keys[index - 1].At + kCurveKeyGap;
    const float high = index + 1 >= keys.size() ? 1.0f : keys[index + 1].At - kCurveKeyGap;
    return low > high ? keys[index].At : std::clamp(at, low, high);
}

// Inserted in order; none when `capacity` keys are held, the place is off the
// span, or another key is within kCurveKeyGap of it.
template <typename Key>
std::optional<std::size_t> InsertKey(std::vector<Key>& keys, Key key, std::size_t capacity)
{
    if (keys.size() >= capacity || !(key.At >= 0.0f && key.At <= 1.0f))
        return std::nullopt;
    const auto after = std::find_if(keys.begin(), keys.end(), [&](const Key& held) { return held.At > key.At; });
    const auto close = [&](const Key& held) { return held.At > key.At - kCurveKeyGap && held.At < key.At + kCurveKeyGap; };
    if ((after != keys.end() && close(*after)) || (after != keys.begin() && close(*(after - 1))))
        return std::nullopt;
    const std::size_t index = static_cast<std::size_t>(after - keys.begin());
    keys.insert(after, key);
    return index;
}

// False for the last key, which a curve always keeps, or an index past the end.
template <typename Key>
bool RemoveKey(std::vector<Key>& keys, std::size_t index)
{
    if (keys.size() <= 1 || index >= keys.size())
        return false;
    keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

// Moves key `index` toward `at`, held by HeldPlace, so it never passes a neighbour.
template <typename Key>
void MoveKey(std::vector<Key>& keys, std::size_t index, float at)
{
    if (index < keys.size())
        keys[index].At = HeldPlace(std::span<const Key>(keys), index, at);
}

// Moves a curve key to `target`, its place held as MoveKey holds it and its value
// to [low, high].
void MoveCurveKey(std::vector<CurveKey>& keys, std::size_t index, CurveKey target, float low, float high);
