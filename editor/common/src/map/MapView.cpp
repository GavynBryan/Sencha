#include "map/MapView.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
constexpr float kZoomPerStep = 1.15f;
// Keeps a map of one point, or of none, from being scaled without end.
constexpr float kLeastSpan = 1e-3f;

// Where the map's origin lies for `span` to lie in the middle of `room`, or to begin with it when it is longer.
float FramedCorner(float begins, float span, float roomBegins, float room)
{
    return roomBegins + std::max(room - span, 0.0f) * 0.5f - begins;
}
} // namespace

void MapView::Refine(float times)
{
    Corner = Corner * times;
    Scale *= times;
}

void MapView::Zoom(Vec2d inWindow, float steps, const MapZoomLimits& limits)
{
    const Vec2d held = ToMap(inWindow);
    Scale = std::clamp(Scale * std::pow(kZoomPerStep, steps), limits.Least, limits.Most);
    Corner = inWindow - held * Scale;
}

MapView MapView::Framing(const Rect2d& onMap, const Rect2d& area)
{
    using Limits = std::numeric_limits<float>;
    return Framing(onMap, area, { .Least = Limits::min(), .Most = Limits::max() });
}

MapView MapView::Framing(const Rect2d& onMap, const Rect2d& area, const MapZoomLimits& limits)
{
    MapView view;
    view.Scale = std::clamp(std::min(area.Width() / std::max(onMap.Width(), kLeastSpan),
                                     area.Height() / std::max(onMap.Height(), kLeastSpan)),
                            limits.Least, limits.Most);
    const Rect2d seen(onMap.Min() * view.Scale, onMap.Size * view.Scale);
    view.Corner = { FramedCorner(seen.Min().X, seen.Width(), area.Min().X, area.Width()),
                    FramedCorner(seen.Min().Y, seen.Height(), area.Min().Y, area.Height()) };
    return view;
}
