#pragma once

#include <graphics/GpuFrameRetirement.h>
#include <graphics/RetiredSlotQueue.h>

#include <cstddef>
#include <cstdint>
#include <vector>

// Every slot holds this many vertices and indices, 2 KiB together, and so one piece of a mark.
inline constexpr std::uint32_t kDecalSlotVertices = 32;
inline constexpr std::uint32_t kDecalSlotIndices = 96;

// Slots enough that a new piece never waits for one: a slot given up is read by the frames under way until they
// finish, and each of those frames may have given up as many as it took. docs/renderer/decals.md, "Slots".
[[nodiscard]] constexpr std::uint32_t DecalSlotsFor(std::uint32_t mostLiving, std::uint32_t mostNewPerFrame,
                                                    std::uint32_t framesInFlight)
{
    return mostLiving + mostNewPerFrame * framesInFlight;
}

// Which slots of the marks' buffers may be written.
class DecalSlotPool
{
public:
    DecalSlotPool() = default;
    explicit DecalSlotPool(std::uint32_t slots);

    // Makes free the slots given up in frames the GPU has finished.
    void Reclaim(GpuFrameRetirement clock);

    [[nodiscard]] std::size_t FreeCount() const { return Free.size(); }
    // Only while FreeCount is above zero.
    [[nodiscard]] std::uint32_t Take();
    // The newest frame begun may still draw the slot.
    void GiveUp(std::uint32_t slot, GpuFrameRetirement clock) { GivenUp.Push(slot, clock.Stamp()); }

    [[nodiscard]] std::uint32_t SlotCount() const { return Slots; }

private:
    std::uint32_t Slots = 0;
    std::vector<std::uint32_t> Free;
    RetiredSlotQueue GivenUp;
};
