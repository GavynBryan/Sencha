#include <graphics/vulkan/ReflectionBlurPass.h>

#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/VulkanBarriers.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanImageService.h>
#include <graphics/vulkan/VulkanImageUploadValidation.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanSamplerCache.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <render/LightGpuTypes.h>
#include <shaders/kReflectionBlurCompSpv.h>

#include <volk.h>

#include <array>
#include <cassert>

namespace
{
// Must match reflection_blur.comp.glsl's local size.
constexpr std::uint32_t kWorkGroupSize = 8;
static_assert(kSceneColorFormat == VK_FORMAT_R16G16B16A16_SFLOAT, "reflection_blur.comp.glsl writes rgba16f");

constexpr std::array kBindings{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE };

struct BlurPush
{
    float Roughness = 0.0f;
};
static_assert(sizeof(BlurPush) <= kGuaranteedPushConstantBytes);
} // namespace

void ReflectionBlurPass::Setup(const RendererServices& services)
{
    Device = services.Device->GetDevice();
    Images = services.Images;
    Samplers = services.Samplers;
    Shaders = services.Shaders;
    Pipelines = services.Pipelines;
    Shader = Shaders->CreateModuleFromSpirv(kReflectionBlurCompSpv, kReflectionBlurCompSpvWordCount, "Reflection blur");
}

bool ReflectionBlurPass::CreateLevelSets(ImageHandle picture, ImageHandle slots)
{
    assert(LevelSets.empty() && "Made once between Setup and Teardown");
    Slots = slots;
    if (!Layout.Create(Device, kBindings, sizeof(BlurPush)))
        return false;
    Pipeline = Pipelines->GetComputePipeline({ Shader, Layout.GetPipelineLayout() });
    Levels = Images->GetMipLevels(slots);
    assert(Levels > 1 && "The roughness of a level is its share of the way to the last");
    Pool = Layout.CreatePool(kMaxReflectionCubes * Levels);
    if (Pipeline == VK_NULL_HANDLE || Pool == VK_NULL_HANDLE)
        return false;
    for (std::uint32_t slot = 0; slot < kMaxReflectionCubes; ++slot)
        for (std::uint32_t level = 0; level < Levels; ++level)
            if (!AddLevelSet(picture, slot, level))
                return false;
    return true;
}

bool ReflectionBlurPass::AddLevelSet(ImageHandle picture, std::uint32_t slot, std::uint32_t level)
{
    const VkDescriptorSet set = Layout.AllocateSet(Pool);
    // The slot's own layers alone: the other slots stay readable while this one is written.
    const VkImageView target = Images->GetPartView(Slots, {
        .ViewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
        .MipLevel = level,
        .FirstLayer = slot * kReflectionCubeFaces,
        .LayerCount = kReflectionCubeFaces,
    });
    if (set == VK_NULL_HANDLE || target == VK_NULL_HANDLE)
        return false;

    const std::array<VkDescriptorImageInfo, kBindings.size()> images{ {
        { Samplers->GetLinearClamp(), Images->GetSampledView(picture), Images->GetSampledLayout(picture) },
        { VK_NULL_HANDLE, target, VK_IMAGE_LAYOUT_GENERAL },
    } };
    std::array<VkWriteDescriptorSet, kBindings.size()> writes{};
    for (std::uint32_t binding = 0; binding < writes.size(); ++binding)
    {
        writes[binding].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[binding].dstSet = set;
        writes[binding].dstBinding = binding;
        writes[binding].descriptorCount = 1;
        writes[binding].descriptorType = kBindings[binding];
        writes[binding].pImageInfo = &images[binding];
    }
    vkUpdateDescriptorSets(Device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    LevelSets.push_back(set);
    return true;
}

void ReflectionBlurPass::Record(VkCommandBuffer cmd, std::uint32_t slot) const
{
    VulkanBarriers::ImageTransition slotTransition{
        .Image = Images->GetImage(Slots),
        .OldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .NewLayout = VK_IMAGE_LAYOUT_GENERAL,
        .SrcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .DstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .DstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
        .LevelCount = Levels,
        .BaseArrayLayer = slot * kReflectionCubeFaces,
        .LayerCount = kReflectionCubeFaces,
    };
    VulkanBarriers::TransitionImage(cmd, slotTransition);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, Pipeline);
    for (std::uint32_t level = 0; level < Levels; ++level)
    {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, Layout.GetPipelineLayout(), 0, 1,
                                &LevelSets[slot * Levels + level], 0, nullptr);
        const BlurPush push{ static_cast<float>(level) / static_cast<float>(Levels - 1) };
        vkCmdPushConstants(cmd, Layout.GetPipelineLayout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        const std::uint32_t texels = MipExtent(Images->GetExtent(Slots).width, level);
        const std::uint32_t groups = (texels + kWorkGroupSize - 1) / kWorkGroupSize;
        vkCmdDispatch(cmd, groups, groups, kReflectionCubeFaces);
    }

    slotTransition.OldLayout = VK_IMAGE_LAYOUT_GENERAL;
    slotTransition.NewLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    slotTransition.SrcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    slotTransition.DstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    slotTransition.SrcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    slotTransition.DstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    VulkanBarriers::TransitionImage(cmd, slotTransition);
}

void ReflectionBlurPass::Teardown()
{
    LevelSets.clear();
    if (Pool != VK_NULL_HANDLE)
        vkDestroyDescriptorPool(Device, Pool, nullptr);
    Pool = VK_NULL_HANDLE;
    Pipeline = VK_NULL_HANDLE;
    Layout.Destroy();
    Shaders->Destroy(Shader);
    Shader = {};
    Slots = {};
    Levels = 0;
}
