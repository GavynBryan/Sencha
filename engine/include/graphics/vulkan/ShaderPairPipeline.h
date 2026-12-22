#pragma once

#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanShaderCache.h>

#include <cstddef>
#include <cstdint>
#include <span>

class Logger;

struct ShaderPairPipelineConfig
{
    // Names both shaders, the pipelines built and the setup errors.
    const char* Name = "";
    std::span<const std::uint32_t> VertexSpirv;
    std::span<const std::uint32_t> FragmentSpirv;
    // The one input block. Setup fails without one, or with one over kGuaranteedPushConstantBytes.
    std::uint32_t PushConstantBytes = 0;
    VkShaderStageFlags PushStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
};

// A vertex and fragment shader, the pipeline layout they share, and the pipelines a
// pass builds over them: docs/renderer/features-and-passes.md, "ShaderPairPipeline".
class ShaderPairPipeline
{
public:
    // False leaves it inert, with the reason written to `log`.
    [[nodiscard]] bool Setup(const RendererServices& services, const ShaderPairPipelineConfig& config, Logger* log);
    void Teardown();

    [[nodiscard]] bool IsReady() const { return Layout != VK_NULL_HANDLE; }

    // `state` with this pair's shaders and layout and `formats` filled in, named `name`
    // or the pair's. VK_NULL_HANDLE when not ready or the build fails.
    [[nodiscard]] VkPipeline Build(GraphicsPipelineDesc state, const AttachmentFormatKey& formats,
                                   const char* name = nullptr) const;

    [[nodiscard]] VkPipelineLayout GetLayout() const { return Layout; }
    // `block` is the whole block declared at Setup.
    void Push(VkCommandBuffer cmd, std::span<const std::byte> block) const;

private:
    const char* Name = "";
    VkDevice Device = VK_NULL_HANDLE;
    VulkanShaderCache* Shaders = nullptr;
    VulkanPipelineCache* Pipelines = nullptr;
    ShaderHandle VertexShader;
    ShaderHandle FragmentShader;
    VkPipelineLayout Layout = VK_NULL_HANDLE;
    std::uint32_t PushConstantBytes = 0;
    VkShaderStageFlags PushStages = 0;
};
