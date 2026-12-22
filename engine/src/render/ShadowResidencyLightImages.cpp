#include <render/ShadowResidency.h>

#include "SpotTileSchedule.h"

#include <render/LightImageCasters.h>

#include <algorithm>

// The part of ShadowResidency that serves lights carried through links, after every other light.
// docs/renderer/shadows.md, "Lights carried through links".

void ShadowResidency::SetAsideLightImageTiles()
{
    for (std::uint32_t record = 0; record < kMaxSpotShadows; ++record)
        if (LightImageSlots[record].Live)
            Atlas.Free(LightImageTiles[record]);
}

void ShadowResidency::UpdateLightImages(std::span<const SpotShadowRequest> requests,
                                        std::span<const ShadowCasterEvent> events,
                                        const ShadowResidencyBudgets& budgets)
{
    if (requests.empty() && LiveLightImageSlotCount() == 0)
        return;
    const std::uint32_t maxSlots = std::min(budgets.MaxSlots, kMaxSpotShadows);
    TakeBackLightImageTiles(requests, maxSlots);
    InvalidateLightImages(requests, events);
    GrantLightImageSlots(requests, maxSlots);
    ScheduleLightImageViews(requests, budgets);
    for (std::uint32_t record = 0; record < kMaxSpotShadows; ++record)
    {
        const ShadowSlotState& slot = LightImageSlots[record];
        if (slot.Live && slot.EverRendered)
            FrameLightImageGrants.push_back(
                SpotShadowGrant{ .LightIndex = requests[slot.RequestIndex].LightIndex, .SlotIndex = record });
    }
}

void ShadowResidency::TakeBackLightImageTiles(std::span<const SpotShadowRequest> requests, std::uint32_t maxSlots)
{
    // Requests come strongest first, so the weakest lose their tiles when there is no room for all.
    ShadowSlotState previous[kMaxSpotShadows];
    std::ranges::copy(LightImageSlots, previous);
    std::ranges::fill(LightImageSlots, ShadowSlotState{});
    for (std::uint32_t requestIndex = 0; requestIndex < static_cast<std::uint32_t>(requests.size()); ++requestIndex)
    {
        const SpotShadowRequest& request = requests[requestIndex];
        const auto held = std::ranges::find_if(
            previous, [&](const ShadowSlotState& slot) { return slot.Live && slot.Owner == request.Key; });
        if (held == std::end(previous))
            continue;
        const auto record = static_cast<std::uint32_t>(held - previous);
        if (!TryTakeBackLightImageTile(record, request, maxSlots))
            continue;
        ShadowSlotState& kept = LightImageSlots[record];
        kept = *held;
        kept.RequestIndex = requestIndex;
        kept.Policy = request.Policy;
        kept.ScheduledThisFrame = false;
        AskAgainForFullLightImageTile(record, request.TileSize);
    }
}

bool ShadowResidency::TryTakeBackLightImageTile(std::uint32_t record, const SpotShadowRequest& request,
                                                std::uint32_t maxSlots)
{
    return IsRecordFree(record) && LiveSpotRecordCount() < maxSlots
        && LightImageRequestedTileSizes[record] == request.TileSize && Atlas.Reallocate(LightImageTiles[record]);
}

// A tile granted smaller than asked for, for want of room, is asked for at its full size again, as an ordinary
// light's is. It is drawn again only if it lands somewhere else.
void ShadowResidency::AskAgainForFullLightImageTile(std::uint32_t record, std::uint32_t tileSize)
{
    ShadowAtlasAllocation& tile = LightImageTiles[record];
    if (tile.Size >= tileSize)
        return;
    const ShadowAtlasAllocation before = tile;
    Atlas.Free(tile);
    tile = AllocateWithDowngrade(tileSize);
    if (tile == before)
        return;
    ShadowSlotState& slot = LightImageSlots[record];
    slot.EverRendered = false;
    MarkInvalid(slot);
}

void ShadowResidency::InvalidateLightImages(std::span<const SpotShadowRequest> requests,
                                            std::span<const ShadowCasterEvent> events)
{
    for (ShadowSlotState& slot : LightImageSlots)
    {
        if (!slot.Live || slot.Policy == ShadowUpdatePolicy::EveryFrame)
            continue;
        const SpotShadowRequest& request = requests[slot.RequestIndex];
        // A Static light's image too: its map is of one placing of the link, which is not the light's doing.
        if (slot.StateHash != request.StateHash)
            MarkInvalid(slot);
        if (slot.Policy != ShadowUpdatePolicy::OnChange || slot.Invalid || events.empty()
            || !request.CarriedThrough.has_value())
            continue;
        const LightImageCasterFilter filter(request.ViewProjection, *request.CarriedThrough);
        if (std::ranges::any_of(events, [&](const ShadowCasterEvent& event) { return filter.MayCast(event.Bounds); }))
            MarkInvalid(slot);
    }
}

void ShadowResidency::GrantLightImageSlots(std::span<const SpotShadowRequest> requests, std::uint32_t maxSlots)
{
    for (std::uint32_t requestIndex = 0; requestIndex < static_cast<std::uint32_t>(requests.size()); ++requestIndex)
    {
        if (IsShadowRequestGranted(std::span<const ShadowSlotState>(LightImageSlots), requestIndex))
            continue;
        const SpotShadowRequest& request = requests[requestIndex];
        const ShadowAtlasAllocation tile = AllocateLightImageTile(request.TileSize, maxSlots);
        if (!tile.IsValid())
            return; // no room for this one, and none for a weaker
        const std::optional<std::uint32_t> record = FirstFreeSpotRecord();
        if (!record.has_value())
        {
            Atlas.Free(tile);
            return;
        }
        LightImageTiles[*record] = tile;
        LightImageRequestedTileSizes[*record] = request.TileSize;
        SpotRendered[*record] = {};
        ShadowSlotState& slot = LightImageSlots[*record];
        slot = ShadowSlotState{ .Live = true,
                                .Owner = request.Key,
                                .Policy = request.Policy,
                                .StateHash = request.StateHash,
                                .AcquiredFrame = FrameNumber,
                                .RequestIndex = requestIndex };
        MarkInvalid(slot);
    }
}

ShadowAtlasAllocation ShadowResidency::AllocateLightImageTile(std::uint32_t tileSize, std::uint32_t maxSlots)
{
    for (;;)
    {
        if (LiveSpotRecordCount() < maxSlots)
        {
            const ShadowAtlasAllocation tile = AllocateWithDowngrade(tileSize);
            if (tile.IsValid())
                return tile;
        }
        if (!ReleaseLongUnrequestedSlot())
            return {};
    }
}

bool ShadowResidency::ReleaseLongUnrequestedSlot()
{
    ShadowSlotState* longest = nullptr;
    for (ShadowSlotState& slot : Slots)
    {
        if (!slot.Live || FrameNumber - slot.LastRequestedFrame < kUnrequestedFramesBeforeImageTakesSlot)
            continue;
        if (longest == nullptr || slot.LastRequestedFrame < longest->LastRequestedFrame)
            longest = &slot;
    }
    if (longest == nullptr)
        return false;
    ReleaseSlot(*longest);
    return true;
}

void ShadowResidency::ScheduleLightImageViews(std::span<const SpotShadowRequest> requests,
                                              const ShadowResidencyBudgets& budgets)
{
    // Zero lifts the clamp, so it cannot stand for no views left.
    std::uint32_t views = 0;
    if (budgets.MaxViewsPerFrame != 0)
    {
        const auto taken = static_cast<std::uint32_t>(FrameViews.size() + FramePointFaces.size());
        if (taken >= budgets.MaxViewsPerFrame)
            return;
        views = budgets.MaxViewsPerFrame - taken;
    }
    SpotScheduleContext context{
        .Requests = requests,
        .SlotsBase = LightImageSlots,
        .Allocations = LightImageTiles,
        .Rendered = SpotRendered,
        .Views = &FrameViews,
        .FrameNumber = FrameNumber,
    };
    ShadowSlotPool pool = SpotTilePool(LightImageSlots, context);
    ScheduleShadowSubViews(std::span(&pool, 1), views, budgets.MinInvalidatedViewsPerFrame);
}

std::uint32_t ShadowResidency::LiveSpotRecordCount() const
{
    return LiveSpotSlotCount() + LiveLightImageSlotCount();
}

std::optional<std::uint32_t> ShadowResidency::FirstFreeSpotRecord() const
{
    for (std::uint32_t record = 0; record < kMaxSpotShadows; ++record)
        if (IsRecordFree(record))
            return record;
    return std::nullopt;
}
