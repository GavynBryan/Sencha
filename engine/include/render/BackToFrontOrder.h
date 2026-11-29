#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <vector>

// Fills `order` with 0..count-1, farthest `centreOf(index)` from `viewPosition`
// first. Blending is order-dependent, so this is a correctness sort, not a state
// optimization. Distance rather than a projected view depth because it needs
// nothing but the camera position -- no forward axis to get wrong per host --
// and the failure cases (large coplanar surfaces crossing at grazing angles)
// are shared by both metrics. Ties break by index, so the order is
// deterministic whenever the caller's order is. `order` and `keys` are
// caller-retained scratch: cleared and refilled, never shrunk.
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
