#pragma once

// Pulls an overlay drawn in a surface's own plane nearer the eye, so it draws over the surface.
// Constant covers a surface seen face on, Slope one seen at a grazing angle.
struct OverlayDepthBias
{
    static constexpr float Constant = -4.0f;
    static constexpr float Slope = -1.0f;
};
