#pragma once

#include <graphics/FrameScratchRing.h>
#include <render/LinkedViewDrawPlan.h>
#include <render/RenderViewFrame.h>

#include <cstddef>
#include <cstdint>

// What a view's draws take from the frame scratch, each stream rounded to its binding's alignment.
// A uniform block's need includes the worst padding before it, which the ring charges to its pool.

[[nodiscard]] LinkedViewScratchNeeds ScratchNeedsOf(const RenderViewFrame& view, std::size_t surfaces,
                                                    std::uint64_t uniformAlignment);

// A queue's blended items: a uniform block of their own and an instance stream.
[[nodiscard]] ScratchNeed BlendedScratchNeed(std::size_t items, std::uint64_t uniformAlignment);

// How many of `decals` fit in `room` while `keptFree` stays free for what the view draws after them.
[[nodiscard]] std::uint32_t DecalsThatFit(const ScratchRoom& room, const ScratchNeed& keptFree,
                                          std::uint32_t decals);
