#include <render/decal_marks/DecalSlotPool.h>

#include <cassert>
#include <numeric>
#include <optional>

DecalSlotPool::DecalSlotPool(std::uint32_t slots)
    : Slots(slots)
    , Free(slots)
{
    std::iota(Free.rbegin(), Free.rend(), 0u);
}

void DecalSlotPool::Reclaim(GpuFrameRetirement clock)
{
    while (const std::optional<std::uint32_t> slot = GivenUp.TryPop(clock))
        Free.push_back(*slot);
}

std::uint32_t DecalSlotPool::Take()
{
    assert(!Free.empty());
    const std::uint32_t slot = Free.back();
    Free.pop_back();
    return slot;
}
