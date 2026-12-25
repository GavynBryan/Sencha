#pragma once

#include <graphics/ImageHandle.h>
#include <graphics/ShaderHandle.h>
#include <graphics/vulkan/ComputePassLayout.h>
#include <graphics/vulkan/Renderer.h>

#include <cstdint>
#include <vector>

// Writes a room's picture into its slot, each level as a rougher surface shows it.
// docs/renderer/reflections.md, "The blur".
class ReflectionBlurPass
{
public:
    void Setup(const RendererServices& services);
    void Teardown();

    // Once, before the first Record. `picture` is one cube with a mip chain. `slots` is kMaxReflectionCubes cubes
    // of kSceneColorFormat that can be stored to, with two levels or more. Both outlive the pass.
    [[nodiscard]] bool CreateLevelSets(ImageHandle picture, ImageHandle slots);

    // From the picture, as RecordMipChain leaves it for compute, into the slot, which is left for fragment
    // shaders to sample.
    void Record(VkCommandBuffer cmd, std::uint32_t slot) const;

private:
    [[nodiscard]] bool AddLevelSet(ImageHandle picture, std::uint32_t slot, std::uint32_t level);

    VkDevice Device = VK_NULL_HANDLE;
    VulkanImageService* Images = nullptr;
    VulkanSamplerCache* Samplers = nullptr;
    VulkanShaderCache* Shaders = nullptr;
    VulkanPipelineCache* Pipelines = nullptr;

    ShaderHandle Shader;
    ComputePassLayout Layout;
    VkPipeline Pipeline = VK_NULL_HANDLE;
    VkDescriptorPool Pool = VK_NULL_HANDLE;
    ImageHandle Slots;
    std::uint32_t Levels = 0;
    // Slot by slot, each its levels from the sharpest.
    std::vector<VkDescriptorSet> LevelSets;
};
