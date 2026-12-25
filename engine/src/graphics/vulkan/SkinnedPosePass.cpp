#include <graphics/vulkan/SkinnedPosePass.h>

#include <volk.h>

#include <graphics/FrameScratchRing.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanPhysicalDeviceService.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <assets/static_mesh/StaticMeshVertex.h>
#include <shaders/kSkinPoseCompSpv.h>

#include <algorithm>
#include <array>

namespace
{
// Must match skin_pose.comp.glsl's local_size_x.
constexpr std::uint32_t kWorkGroupSize = 64;

struct SkinPosePush
{
    std::uint32_t VertexCount = 0;
};
static_assert(sizeof(SkinPosePush) <= kGuaranteedPushConstantBytes);

// Rest vertices, influences, palette, posed out.
constexpr std::array kBindings{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER };
} // namespace

void SkinnedPosePass::Setup(const RendererServices& services, std::uint32_t maxDispatches)
{
    MaxDispatches = maxDispatches;
    Buffers = services.Buffers;
    Pipelines = services.Pipelines;
    Shaders = services.Shaders;
    Log = services.Logging != nullptr
        ? &services.Logging->GetLogger<SkinnedPosePass>() : nullptr;
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    if (services.PhysicalDevice != nullptr)
    {
        StorageOffsetAlignment =
            services.PhysicalDevice->GetProperties().limits.minStorageBufferOffsetAlignment;
        if (StorageOffsetAlignment == 0)
            StorageOffsetAlignment = 1;
        if (Log != nullptr && StorageOffsetAlignment > kMaxDescriptorOffsetAlignment)
        {
            // Vulkan caps this limit at 256, which is what the palette packing
            // upstream aligns to without querying anything.
            Log->Error("minStorageBufferOffsetAlignment is {}, above the {} byte "
                       "ceiling palette packing assumes; poses will be skipped",
                       StorageOffsetAlignment, kMaxDescriptorOffsetAlignment);
        }
    }
    if (Device == VK_NULL_HANDLE || Shaders == nullptr)
        return;

    ComputeShader = Shaders->CreateModuleFromSpirv(
        kSkinPoseCompSpv, kSkinPoseCompSpvWordCount, "Skin pose compute");

    if (!Layout.Create(Device, kBindings, sizeof(SkinPosePush)))
    {
        // Skinned instances fall back to rest geometry from here -- visible as
        // characters frozen at bind pose, with nothing else to explain it.
        if (Log != nullptr)
            Log->Error("Skin pose layout creation failed; skinned meshes will draw at rest");
        return;
    }

    // One pool per frame in flight, reset each frame before its jobs
    // allocate; a set lives exactly as long as its slot's recording.
    for (VkDescriptorPool& pool : Pools)
    {
        pool = Layout.CreatePool(std::max(MaxDispatches, 1u));
        if (pool == VK_NULL_HANDLE && Log != nullptr)
            Log->Error("Skin pose descriptor pool creation failed; frames using "
                       "this slot will draw skinned meshes at rest");
    }
}

BufferHandle SkinnedPosePass::CreatePosedBuffer(std::uint32_t vertexCount)
{
    if (Buffers == nullptr || vertexCount == 0)
        return {};
    return Buffers->Create(BufferCreateInfo{
        .Size = PosedBufferBytes(vertexCount),
        .Usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
               | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        .Memory = BufferMemory::GpuOnly,
        .DebugName = "Posed skinned vertices",
    });
}

std::uint64_t SkinnedPosePass::PosedBufferBytes(std::uint32_t vertexCount)
{
    return static_cast<std::uint64_t>(vertexCount) * sizeof(StaticMeshVertex);
}

void SkinnedPosePass::DestroyPosedBuffer(BufferHandle buffer)
{
    if (Buffers != nullptr && buffer.IsValid())
        Buffers->Destroy(buffer);
}

void SkinnedPosePass::Record(const FrameContext& frame,
                             std::span<const SkinnedPoseDispatch> dispatches,
                             std::span<std::uint8_t> recordedFlags)
{
    if (dispatches.empty() || Pipelines == nullptr || Buffers == nullptr
        || Layout.GetPipelineLayout() == VK_NULL_HANDLE
        || frame.FrameInFlightIndex >= Pools.size())
    {
        return;
    }
    VkDescriptorPool pool = Pools[frame.FrameInFlightIndex];
    if (pool == VK_NULL_HANDLE)
        return;

    const VkPipeline pipeline = Pipelines->GetComputePipeline(
        ComputePipelineDesc{ ComputeShader, Layout.GetPipelineLayout() });
    if (pipeline == VK_NULL_HANDLE)
        return;

    vkResetDescriptorPool(Device, pool, 0);
    vkCmdBindPipeline(frame.Cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

    std::uint32_t recorded = 0;
    for (std::size_t index = 0; index < dispatches.size(); ++index)
    {
        const SkinnedPoseDispatch& dispatch = dispatches[index];
        if (recorded >= MaxDispatches)
            break;
        const VkBuffer rest = Buffers->GetBuffer(dispatch.RestVertices);
        const VkBuffer influences = Buffers->GetBuffer(dispatch.Influences);
        const VkBuffer posed = Buffers->GetBuffer(dispatch.PosedVertices);
        const VkBuffer palette = Buffers->GetBuffer(dispatch.PaletteBuffer);
        if (rest == VK_NULL_HANDLE || influences == VK_NULL_HANDLE
            || posed == VK_NULL_HANDLE || palette == VK_NULL_HANDLE
            || dispatch.VertexCount == 0)
        {
            continue;
        }
        if (dispatch.PaletteOffset % StorageOffsetAlignment != 0)
        {
            // Writing this into a descriptor would be undefined behavior the
            // validation layers report as VUID-VkWriteDescriptorSet-descriptorType-00327.
            if (Log != nullptr)
            {
                Log->Error("Palette offset {} is not a multiple of the device's {} byte "
                           "storage alignment; skipping the dispatch",
                           dispatch.PaletteOffset, StorageOffsetAlignment);
            }
            continue;
        }

        const VkDescriptorSet set = Layout.AllocateSet(pool);
        if (set == VK_NULL_HANDLE)
            break;

        const std::array<VkDescriptorBufferInfo, kBindings.size()> buffers{ {
            { rest, 0, VK_WHOLE_SIZE },
            { influences, 0, VK_WHOLE_SIZE },
            { palette, dispatch.PaletteOffset, dispatch.PaletteBytes },
            { posed, 0, VK_WHOLE_SIZE },
        } };
        std::array<VkWriteDescriptorSet, kBindings.size()> writes{};
        for (std::uint32_t binding = 0; binding < writes.size(); ++binding)
        {
            writes[binding].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[binding].dstSet = set;
            writes[binding].dstBinding = binding;
            writes[binding].descriptorCount = 1;
            writes[binding].descriptorType = kBindings[binding];
            writes[binding].pBufferInfo = &buffers[binding];
        }
        vkUpdateDescriptorSets(Device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

        vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                                Layout.GetPipelineLayout(), 0, 1, &set, 0, nullptr);
        const SkinPosePush push{ dispatch.VertexCount };
        vkCmdPushConstants(frame.Cmd, Layout.GetPipelineLayout(), VK_SHADER_STAGE_COMPUTE_BIT,
                           0, sizeof(push), &push);
        vkCmdDispatch(frame.Cmd,
                      (dispatch.VertexCount + kWorkGroupSize - 1) / kWorkGroupSize,
                      1, 1);
        recordedFlags[index] = 1;
        ++recorded;
    }

    if (recorded > 0)
    {
        // The dispatches' storage writes become visible to this frame's
        // vertex fetches of the posed buffers. Cross-frame reuse of a slot's
        // buffer needs nothing extra: the frame service's fence wait already
        // orders it.
        VkMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT;
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(frame.Cmd, &dependency);
    }
}

void SkinnedPosePass::Teardown()
{
    for (VkDescriptorPool& pool : Pools)
    {
        if (pool != VK_NULL_HANDLE && Device != VK_NULL_HANDLE)
            vkDestroyDescriptorPool(Device, pool, nullptr);
        pool = VK_NULL_HANDLE;
    }
    Layout.Destroy();
    if (Shaders != nullptr)
        Shaders->Destroy(ComputeShader);
    ComputeShader = {};
    Pipelines = nullptr;
    Shaders = nullptr;
    Device = VK_NULL_HANDLE;
}
