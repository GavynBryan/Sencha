#pragma once

// The depth of a view's near and far planes in clip space. Near is the larger because a
// float's steps shrink toward 0, as the depth a metre covers does: docs/renderer/depth.md.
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
