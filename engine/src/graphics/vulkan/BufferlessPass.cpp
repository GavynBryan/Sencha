#include <graphics/vulkan/BufferlessPass.h>

#include <volk.h>

#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/ScissorOver.h>
#include <graphics/vulkan/VulkanDebugLabels.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <shaders/kFullscreenVertSpv.h>

#include <cassert>

namespace
{
constexpr VkShaderStageFlags kPushStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
}

bool BufferlessPass::Setup(const RendererServices& services, const BufferlessPassConfig& config)
{
    Config = config;
    if (Config.PushConstantBytes > kGuaranteedPushConstantBytes)
    {
        if (services.Logging != nullptr)
            services.Logging->GetLogger<BufferlessPass>().Error(
                "{}: a {}-byte push constant block is over the {} bytes every Vulkan device offers; nothing will be drawn",
                Config.Name, Config.PushConstantBytes, kGuaranteedPushConstantBytes);
        return false;
    }
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    Shaders = services.Shaders;
    Pipelines = services.Pipelines;
    if (Device != VK_NULL_HANDLE && Shaders != nullptr && Pipelines != nullptr && services.Descriptors != nullptr
        && Config.PushConstantBytes > 0)
    {
        const std::span<const std::uint32_t> vertexSpirv = !Config.VertexSpirv.empty()
            ? Config.VertexSpirv
            : std::span<const std::uint32_t>(kFullscreenVertSpv, kFullscreenVertSpvWordCount);
        VertexShader = Shaders->CreateModuleFromSpirv(vertexSpirv.data(), vertexSpirv.size(), Config.Name);
        FragmentShader =
            Shaders->CreateModuleFromSpirv(Config.FragmentSpirv.data(), Config.FragmentSpirv.size(), Config.Name);
        if (VertexShader.IsValid() && FragmentShader.IsValid())
            Layout = services.Descriptors->GetPipelineLayout({ { kPushStages, 0, Config.PushConstantBytes } });
    }
    if (Layout == VK_NULL_HANDLE && services.Logging != nullptr)
        services.Logging->GetLogger<BufferlessPass>().Error("{}: setup failed; nothing will be drawn", Config.Name);
    return Layout != VK_NULL_HANDLE;
}

void BufferlessPass::Teardown()
{
    if (Shaders != nullptr)
    {
        Shaders->Destroy(VertexShader);
        Shaders->Destroy(FragmentShader);
    }
    *this = BufferlessPass{};
}

bool BufferlessPass::EnsurePipeline(const AttachmentFormatKey& formats)
{
    if (Layout == VK_NULL_HANDLE || formats.Color == VK_FORMAT_UNDEFINED || FailedFormats == formats)
        return false;

    const bool built = Pipeline.Ensure(formats, [&](std::size_t) {
        GraphicsPipelineDesc desc{};
        desc.VertexShader = VertexShader;
        desc.FragmentShader = FragmentShader;
        desc.Layout = Layout;
        desc.CullMode = VK_CULL_MODE_NONE;
        desc.DepthTest = Config.DepthTest;
        desc.DepthWrite = false;
        desc.DepthCompare = kNearestWins;
        desc.ColorBlend = { Config.Blend };
        desc.ColorFormats = { formats.Color };
        desc.DepthFormat = formats.Depth;
        desc.StencilFormat = formats.Stencil;

        const VkPipeline pipeline = Pipelines->GetGraphicsPipeline(desc);
        if (pipeline != VK_NULL_HANDLE)
            VulkanDebugLabels::NameObject(Device, VK_OBJECT_TYPE_PIPELINE,
                                          reinterpret_cast<std::uint64_t>(pipeline), Config.Name);
        return pipeline;
    });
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
    vkCmdPushConstants(frame.Cmd, Layout, kPushStages, 0, Config.PushConstantBytes, push.data());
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
