#pragma once

#include <math/ClipDepth.h>

#include <vulkan/vulkan.h>

// The depth convention of math/ClipDepth.h as Vulkan state: docs/renderer/depth.md.

static_assert(IsNearerDepth(kNearPlaneDepth, kFarPlaneDepth));

// Of two fragments the nearer stays, and the later of two at one depth. In a comparison
// sampler: lit when the receiver is at least as near as what the map holds.
inline constexpr VkCompareOp kNearestWins = VK_COMPARE_OP_GREATER_OR_EQUAL;

inline constexpr VkClearDepthStencilValue kClearToFarPlane{ kFarPlaneDepth, 0 };
// Outside a shadow map reads as lit.
inline constexpr VkBorderColor kFarPlaneBorder = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;

// What a depth bias is multiplied by to push a fragment away from the eye.
inline constexpr float kAwayFromEye = kFarPlaneDepth - kNearPlaneDepth;

// A viewport over part of a target. Vulkan takes the depth range low to high.
[[nodiscard]] constexpr VkViewport ViewportOver(float x, float y, float width, float height)
{
    return VkViewport{ x, y, width, height, kFarPlaneDepth, kNearPlaneDepth };
}

[[nodiscard]] constexpr VkViewport ViewportOver(VkExtent2D target)
{
    return ViewportOver(0.0f, 0.0f, static_cast<float>(target.width), static_cast<float>(target.height));
}
