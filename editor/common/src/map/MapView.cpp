#include "map/MapView.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
constexpr float kZoomPerStep = 1.15f;
// Keeps a map of one point, or of none, from being scaled without end.
constexpr float kLeastSpan = 1e-3f;
} // namespace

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
    view.Corner = area.Center() - onMap.Center() * view.Scale;
    return view;
}
