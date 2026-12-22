#pragma once

#include <graphics/ShaderHandle.h>
#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanPipelineCache.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

class Logger;

struct ShaderPairPipelineConfig
{
    // Prefixes setup errors and names the pipelines built; the shader modules carry no label.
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
    // Tears down first. False leaves it holding nothing, with the reason written to `log`.
    [[nodiscard]] bool Setup(const RendererServices& services, const ShaderPairPipelineConfig& config, Logger* log);
    void Teardown();

    [[nodiscard]] bool IsReady() const { return Layout != VK_NULL_HANDLE; }

    // Overwrites `state`'s shaders, layout, colour attachment (one, `formats.Color`), depth and
    // stencil formats, and names the pipeline `name` or the pair's. VK_NULL_HANDLE when not ready
    // or the build fails.
    [[nodiscard]] VkPipeline Build(GraphicsPipelineDesc state, const AttachmentFormatKey& formats,
                                   const char* name = nullptr) const;

    // Fills `variants` for `formats` unless built, one pipeline per `stateOf(index)`, named
    // `names[index]` when given. False when not ready, a target or depth format is undefined,
    // or a build fails.
    template <std::size_t Count, typename StateFn>
    [[nodiscard]] bool EnsureVariants(PipelineVariantSet<Count, AttachmentFormatKey>& variants,
                                      const AttachmentFormatKey& formats, StateFn&& stateOf,
                                      std::span<const char* const> names = {}) const
    {
        if (!IsReady() || formats.Color == VK_FORMAT_UNDEFINED || formats.Depth == VK_FORMAT_UNDEFINED)
            return false;
        return variants.Ensure(formats, [&](std::size_t index) {
            return Build(stateOf(index), formats, index < names.size() ? names[index] : nullptr);
        });
    }

    [[nodiscard]] VkPipelineLayout GetLayout() const { return Layout; }

    // `block` is the whole block declared at Setup; a block of another size is not pushed,
    // and the first one is logged.
    template <typename Block>
    void Push(VkCommandBuffer cmd, const Block& block)
    {
        static_assert(std::is_trivially_copyable_v<Block>);
        PushBytes(cmd, std::as_bytes(std::span(&block, 1)));
    }
    void PushBytes(VkCommandBuffer cmd, std::span<const std::byte> block);

private:
    const char* Name = "";
    Logger* Log = nullptr;
    VkDevice Device = VK_NULL_HANDLE;
    VulkanShaderCache* Shaders = nullptr;
    VulkanPipelineCache* Pipelines = nullptr;
    ShaderHandle VertexShader;
    ShaderHandle FragmentShader;
    VkPipelineLayout Layout = VK_NULL_HANDLE;
    std::uint32_t PushConstantBytes = 0;
    VkShaderStageFlags PushStages = 0;
    bool LoggedPushMismatch = false;
};
