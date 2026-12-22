#pragma once

#include <math/geometry/2d/Rect2d.h>

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdint>

// The whole pixels of `region` that lie on the target. Empty when none do.
[[nodiscard]] inline VkRect2D ScissorOver(const Rect2d& region, VkExtent2D target)
{
    const auto onTarget = [](float edge, std::uint32_t size) {
        return std::clamp(static_cast<std::int32_t>(edge), 0, static_cast<std::int32_t>(size));
    };
    const std::int32_t left = onTarget(region.Min().X, target.width);
    const std::int32_t top = onTarget(region.Min().Y, target.height);
    const std::int32_t right = std::max(left, onTarget(region.Max().X, target.width));
    const std::int32_t bottom = std::max(top, onTarget(region.Max().Y, target.height));
    return { { left, top }, { static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) } };
}
