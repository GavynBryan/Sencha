#include <render/MaterialShaderCatalog.h>

#include <graphics/SpirvInterface.h>
#include <render/MeshPushConstants.h>
#include <shaders/kMeshForwardVertSpv.h>

#include <algorithm>
#include <atomic>
#include <set>

namespace
{
std::atomic<std::uint64_t> NextStamp{ 1 };

std::string PushMismatch(const SpirvInterface& shader)
{
    if (shader.LastPushMemberOffset.value_or(0) >= sizeof(MeshPushConstants))
        return "its push constants run past the mesh block";
    return {};
}

const SpirvInterface& MeshVertexStage()
{
    static const SpirvInterface stage = ReadSpirvInterface({ kMeshForwardVertSpv, kMeshForwardVertSpvWordCount });
    return stage;
}

std::string VertexMismatch(std::span<const std::uint32_t> spirv)
{
    const SpirvInterface shader = ReadSpirvInterface(spirv);
    if (!shader.Valid)
        return "its vertex stage is not SPIR-V";
    if (!std::ranges::includes(MeshVertexStage().Inputs, shader.Inputs))
        return "its vertex stage reads an attribute a mesh does not have";
    return PushMismatch(shader);
}

std::string FragmentMismatch(std::span<const std::uint32_t> spirv, const std::set<std::uint32_t>& written)
{
    const SpirvInterface shader = ReadSpirvInterface(spirv);
    if (!shader.Valid)
        return "it is not SPIR-V";
    if (!std::ranges::includes(written, shader.Inputs))
        return "it reads an input its vertex stage does not write";
    return PushMismatch(shader);
}

std::string InterfaceMismatch(const MaterialShaderDesc& desc)
{
    if (desc.VertexSpirv.empty() != desc.VertexClipDistanceSpirv.empty())
        return "it has one of its two vertex stages and not the other";
    for (const std::span<const std::uint32_t> vertex : { desc.VertexSpirv, desc.VertexClipDistanceSpirv })
        if (std::string mismatch = vertex.empty() ? std::string{} : VertexMismatch(vertex); !mismatch.empty())
            return mismatch;

    const std::set<std::uint32_t> written =
        desc.VertexSpirv.empty() ? MeshVertexStage().Outputs : ReadSpirvInterface(desc.VertexSpirv).Outputs;
    if (std::string mismatch = FragmentMismatch(desc.FragmentSpirv, written); !mismatch.empty())
        return mismatch;
    if (!desc.MirroredFragmentSpirv.empty() && (!desc.Reads.Depth || !desc.Reads.Color))
        return "it has a mirrored stage, and does not read the scene's depth and colour";
    for (const std::span<const std::uint32_t> second : { desc.MirroredFragmentSpirv, desc.PolishedFragmentSpirv })
        if (std::string mismatch = second.empty() ? std::string{} : FragmentMismatch(second, written); !mismatch.empty())
            return mismatch;
    return {};
}
} // namespace

MaterialShaderCatalog::MaterialShaderCatalog()
    : Stamp_(NextStamp++)
{
}

MaterialShaderId MaterialShaderCatalog::Register(const MaterialShaderDesc& desc)
{
    SceneReads reads = desc.Reads;
    reads.Mirrored = !desc.MirroredFragmentSpirv.empty();
    return Add("material shader",
               MaterialShaderType{ .Name = std::string(desc.Name),
                                   .FragmentSpirv = { desc.FragmentSpirv.begin(), desc.FragmentSpirv.end() },
                                   .Reads = reads,
                                   .VertexSpirv = { desc.VertexSpirv.begin(), desc.VertexSpirv.end() },
                                   .VertexClipDistanceSpirv = { desc.VertexClipDistanceSpirv.begin(),
                                                                desc.VertexClipDistanceSpirv.end() },
                                   .MirroredFragmentSpirv = { desc.MirroredFragmentSpirv.begin(),
                                                              desc.MirroredFragmentSpirv.end() },
                                   .PolishedFragmentSpirv = { desc.PolishedFragmentSpirv.begin(),
                                                              desc.PolishedFragmentSpirv.end() },
                                   .ReadsSweep = desc.ReadsSweep },
               InterfaceMismatch(desc));
}
