#pragma once

#include <math/geometry/2d/Rect2d.h>

// How far a map may be zoomed, in window pixels for each of its units.
struct MapZoomLimits
{
    float Least = 0.0f;
    float Most = 0.0f;
};

// Where a map is seen from: what turns its units into window pixels and back.
struct MapView
{
    // The window point the map's origin is at.
    Vec2d Corner{};
    // Window pixels for each unit.
    float Scale = 1.0f;

    [[nodiscard]] Vec2d ToWindow(Vec2d onMap) const { return Corner + onMap * Scale; }
    [[nodiscard]] Rect2d ToWindow(const Rect2d& onMap) const
    {
        return { ToWindow(onMap.Position), onMap.Size * Scale };
    }
    [[nodiscard]] Vec2d ToMap(Vec2d inWindow) const { return (inWindow - Corner) * (1.0f / Scale); }

    bool operator==(const MapView&) const = default;

    void Pan(Vec2d pixels) { Corner += pixels; }
    // The window's own pixels are `times` as fine.
    void Refine(float times);
    // By wheel steps, with what is under `inWindow` staying there.
    void Zoom(Vec2d inWindow, float steps, const MapZoomLimits& limits);

    // All of `onMap` as large as `area` allows, in its middle.
    [[nodiscard]] static MapView Framing(const Rect2d& onMap, const Rect2d& area);
    // One that `limits` keeps from fitting is seen from its beginning.
    [[nodiscard]] static MapView Framing(const Rect2d& onMap, const Rect2d& area, const MapZoomLimits& limits);
};
