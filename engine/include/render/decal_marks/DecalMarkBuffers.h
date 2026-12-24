#pragma once

#include <graphics/BufferHandle.h>
#include <graphics/GpuBuffers.h>
#include <render/decal_marks/DecalSlotPool.h>

#include <cstdint>
#include <span>

struct DecalSlotWrite;

// The memory behind the marks' slots, written by the CPU and read by the GPU in place. It lives as long as the
// device does, so no frame under way can lose it.
class DecalMarkBuffers
{
public:
    DecalMarkBuffers() = default;
    // Holds nothing when either buffer cannot be made.
    DecalMarkBuffers(GpuBuffers buffers, std::uint32_t slots);

    // As asked for, whether or not the buffers could be made.
    [[nodiscard]] std::uint32_t SlotCount() const { return Slots; }
    void Write(std::span<const DecalSlotWrite> pieces);

    [[nodiscard]] bool IsValid() const { return VertexBuffer.IsValid() && IndexBuffer.IsValid(); }
    [[nodiscard]] BufferHandle Vertices() const { return VertexBuffer; }
    // They count from the buffer's first vertex, not the slot's.
    [[nodiscard]] BufferHandle Indices() const { return IndexBuffer; }
    [[nodiscard]] static std::uint32_t FirstIndexOf(std::uint32_t slot) { return slot * kDecalSlotIndices; }

private:
    GpuBuffers Buffers;
    std::uint32_t Slots = 0;
    BufferHandle VertexBuffer;
    BufferHandle IndexBuffer;
};
