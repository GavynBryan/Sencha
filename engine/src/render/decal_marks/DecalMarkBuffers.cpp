#include <render/decal_marks/DecalMarkBuffers.h>

#include <render/decal_marks/DecalMarks.h>

#include <vector>

DecalMarkBuffers::DecalMarkBuffers(GpuBuffers buffers)
    : Buffers(buffers)
{
}

void DecalMarkBuffers::EnsureSlots(std::uint32_t count)
{
    if (count == SlotsAskedFor)
        return;
    SlotsAskedFor = count;
    VertexBuffer = Buffers.Create({ .Size = std::uint64_t{ count } * kDecalSlotVertices * sizeof(StaticMeshVertex),
                                    .Usage = GpuBufferUsage::Vertex,
                                    .Memory = BufferMemory::HostVisible,
                                    .DebugName = "DecalMarkVertices" });
    IndexBuffer = Buffers.Create({ .Size = std::uint64_t{ count } * kDecalSlotIndices * sizeof(std::uint32_t),
                                   .Usage = GpuBufferUsage::Index,
                                   .Memory = BufferMemory::HostVisible,
                                   .DebugName = "DecalMarkIndices" });
}

void DecalMarkBuffers::Write(std::span<const DecalSlotWrite> pieces)
{
    if (!IsValid())
        return;
    std::vector<std::uint32_t> indices;
    for (const auto& [slot, piece] : pieces)
    {
        const std::uint32_t firstVertex = slot * kDecalSlotVertices;
        indices.clear();
        for (const std::uint32_t index : piece.Indices)
            indices.push_back(firstVertex + index);
        (void)Buffers.Upload(VertexBuffer, piece.Vertices.data(), piece.Vertices.size() * sizeof(StaticMeshVertex),
                             std::uint64_t{ firstVertex } * sizeof(StaticMeshVertex));
        (void)Buffers.Upload(IndexBuffer, indices.data(), indices.size() * sizeof(std::uint32_t),
                             std::uint64_t{ FirstIndexOf(slot) } * sizeof(std::uint32_t));
    }
}
