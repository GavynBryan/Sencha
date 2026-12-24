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
    explicit DecalMarkBuffers(GpuBuffers buffers);

    // Makes both buffers the first time, and again only for another count. Not valid when either cannot be made.
    void EnsureSlots(std::uint32_t count);
    void Write(std::span<const DecalSlotWrite> pieces);

    [[nodiscard]] bool IsValid() const { return VertexBuffer.IsValid() && IndexBuffer.IsValid(); }
    [[nodiscard]] BufferHandle Vertices() const { return VertexBuffer; }
    // They count from the buffer's first vertex, not the slot's.
    [[nodiscard]] BufferHandle Indices() const { return IndexBuffer; }
    [[nodiscard]] static std::uint32_t FirstIndexOf(std::uint32_t slot) { return slot * kDecalSlotIndices; }

private:
    GpuBuffers Buffers;
    std::uint32_t SlotsAskedFor = 0;
    BufferHandle VertexBuffer;
    BufferHandle IndexBuffer;
};
