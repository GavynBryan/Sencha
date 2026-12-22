#pragma once

#include <cstdint>

// Vulkan's guaranteed minimum maxPushConstantsSize. Many AMD and Intel devices offer no more.
inline constexpr std::uint32_t kGuaranteedPushConstantBytes = 128;
