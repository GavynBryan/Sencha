#pragma once

#include <render/ShadowResidencyTypes.h>
#include <render/ShadowSlotPool.h>

#include <cstdint>
#include <span>
#include <vector>

// What a spot tile's schedule hook needs, threaded as the pool's self (the hooks are capture-free function
// pointers). Budget accounting stays with the scheduler; the hook only emits the job and stamps the slot.
// Both ShadowResidency.cpp and ShadowResidencyLightImages.cpp schedule spot tiles with it.
struct SpotScheduleContext
{
    std::span<const SpotShadowRequest> Requests;
    const ShadowSlotState* SlotsBase = nullptr;
    const ShadowAtlasAllocation* Allocations = nullptr;
    SpotShadowView* Rendered = nullptr;
    std::vector<SpotShadowViewJob>* Views = nullptr;
    std::uint32_t FrameNumber = 0;
};

[[nodiscard]] ShadowSlotPool SpotTilePool(std::span<ShadowSlotState> slots, SpotScheduleContext& context);
