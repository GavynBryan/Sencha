#include <graphics/vulkan/BufferlessPass.h>

#include <volk.h>

#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/ScissorOver.h>
#include <shaders/kFullscreenVertSpv.h>

#include <cassert>

namespace
{
GraphicsPipelineDesc BufferlessPipelineState(const BufferlessPassConfig& config)
{
    GraphicsPipelineDesc state{};
    state.CullMode = VK_CULL_MODE_NONE;
    state.DepthTest = config.DepthTest;
    state.DepthWrite = false;
    state.DepthCompare = kNearestWins;
    state.ColorBlend = { config.Blend };
    return state;
}
}

bool BufferlessPass::Setup(const RendererServices& services, const BufferlessPassConfig& config)
{
    Config = config;
    const ShaderPairPipelineConfig shaderPair{
        .Name = Config.Name,
        .VertexSpirv = !Config.VertexSpirv.empty() ? Config.VertexSpirv : std::span<const std::uint32_t>(kFullscreenVertSpv),
        .FragmentSpirv = Config.FragmentSpirv,
        .PushConstantBytes = Config.PushConstantBytes,
    };
    Logger* log = services.Logging != nullptr ? &services.Logging->GetLogger<BufferlessPass>() : nullptr;
    return ShaderPair.Setup(services, shaderPair, log);
}

void BufferlessPass::Teardown()
{
    ShaderPair.Teardown();
    *this = BufferlessPass{};
}

bool BufferlessPass::EnsurePipeline(const AttachmentFormatKey& formats)
{
    if (!ShaderPair.IsReady() || formats.Color == VK_FORMAT_UNDEFINED || FailedFormats == formats)
        return false;

    const bool built = Pipeline.Ensure(
        formats, [&](std::size_t) { return ShaderPair.Build(BufferlessPipelineState(Config), formats); });
    if (!built)
        FailedFormats = formats;
    return built;
}

void BufferlessPass::Draw(const FrameContext& frame, const VkViewport& viewport, const VkRect2D& scissor,
                          std::span<const std::byte> push)
{
    assert(push.size() == Config.PushConstantBytes);
    if (push.size() != Config.PushConstantBytes || scissor.extent.width == 0 || scissor.extent.height == 0
        || !EnsurePipeline(frame.AttachmentFormats()))
        return;

    vkCmdBindPipeline(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, Pipeline.Get(0));
    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);
    ShaderPair.PushBytes(frame.Cmd, push);
    vkCmdDraw(frame.Cmd, Config.VertexCount, 1, 0, 0);
}

void BufferlessPass::Draw(const FrameContext& frame, const Rect2d& region, std::span<const std::byte> push)
{
    const float width = region.Max().X - region.Min().X;
    const float height = region.Max().Y - region.Min().Y;
    if (width <= 1.0f || height <= 1.0f)
        return;

    Draw(frame, ViewportOver(region.Min().X, region.Min().Y, width, height), ScissorOver(region, frame.TargetExtent),
         push);
}
