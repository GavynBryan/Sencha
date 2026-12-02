#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <vector>

// Fills `order` with 0..count-1, farthest `centreOf(index)` from `viewPosition` first,
// ties by index; `order` and `keys` are the caller's scratch (docs/renderer/particles.md, "Order").
template <typename CentreOf>
void BuildBackToFrontOrder(std::uint32_t count, const Vec3d& viewPosition, CentreOf&& centreOf,
                           std::vector<std::uint32_t>& order, std::vector<std::uint64_t>& keys)
{
    keys.clear();
    keys.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        const Vec3d offset = centreOf(index) - viewPosition;
        // Never negative, so its bits order as it does; inverted, the farthest sorts first.
        const auto distance = std::bit_cast<std::uint32_t>(offset.Dot(offset));
        keys.push_back(static_cast<std::uint64_t>(~distance) << 32 | index);
    }
    std::sort(keys.begin(), keys.end());
    order.resize(count);
    for (std::uint32_t position = 0; position < count; ++position)
        order[position] = static_cast<std::uint32_t>(keys[position]);
}
