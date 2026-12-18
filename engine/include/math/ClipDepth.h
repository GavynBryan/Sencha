#pragma once

// The depth of a view's near and far planes in clip space. A float's steps are finest near 0, and
// perspective spends depth near the eye, so putting far at 0 evens them out: docs/renderer/depth.md.
inline constexpr float kNearPlaneDepth = 1.0f;
inline constexpr float kFarPlaneDepth = 0.0f;

[[nodiscard]] constexpr bool IsNearerDepth(float depth, float other)
{
    return depth > other;
}

[[nodiscard]] constexpr bool IsBetweenDepthPlanes(float depth)
{
    return depth >= kFarPlaneDepth && depth <= kNearPlaneDepth;
}
