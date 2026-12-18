#pragma once

// Pulls an overlay drawn in a surface's own plane nearer the eye, so it draws over the surface.
// StepsTowardEye covers a surface seen face on, SlopeTowardEye one seen at a grazing angle.
struct OverlayDepthBias
{
    // Headroom over the step or two that a coplanar fill and line round apart.
    static constexpr float StepsTowardEye = 4.0f;
    static constexpr float SlopeTowardEye = 1.0f;
};
