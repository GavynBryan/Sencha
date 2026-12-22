#pragma once

#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanShaderCache.h>

#include <cstdint>
#include <span>

class VulkanDescriptorCache;

// What a screen-space pass over bindless images shares: the bufferless
// triangle, and a pipeline layout of the bindless image set at set 0 plus one
// fragment push block. A pass brings its fragment shaders and decides where
// they draw; it holds the pipelines this builds, since they belong to the
// pipeline cache. A pass that samples nothing is a BufferlessPass instead.
class FullscreenPass
{
public:
    // False leaves the pass inert: BuildPipeline returns null. A block over kGuaranteedPushConstantBytes is refused.
    [[nodiscard]] bool Setup(const RendererServices& services, std::uint32_t pushConstantBytes);
    void Teardown();

    // `testDepth` keeps a fragment only where its depth is at or in front of the
    // scope's depth attachment, for a shader that writes the depth it stands for.
    [[nodiscard]] VkPipeline BuildPipeline(ShaderHandle fragmentShader, const AttachmentFormatKey& formats,
                                           const ColorBlendAttachmentDesc& blend = {},
                                           std::span<const ShaderSpecializationConstant> specialization = {},
                                           bool testDepth = false) const;

    // Covers `extent`, inside a rendering scope the caller has open. `push` is
    // the whole block declared at Setup.
    void Draw(VkCommandBuffer cmd, VkExtent2D extent, VkPipeline pipeline, const void* push) const;
    // The same triangle, shaded only inside `scissor`.
    void Draw(VkCommandBuffer cmd, VkExtent2D extent, VkRect2D scissor, VkPipeline pipeline, const void* push) const;

private:
    VkDevice Device = VK_NULL_HANDLE;
    VulkanShaderCache* Shaders = nullptr;
    VulkanPipelineCache* Pipelines = nullptr;
    VulkanDescriptorCache* Descriptors = nullptr;

    ShaderHandle VertexShader;
    VkPipelineLayout Layout = VK_NULL_HANDLE;
    std::uint32_t PushConstantBytes = 0;
};
