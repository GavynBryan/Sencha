#include <graphics/vulkan/BufferlessPass.h>

#include <volk.h>

#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/VulkanDebugLabels.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <shaders/kFullscreenVertSpv.h>

#include <algorithm>
#include <cassert>

namespace
{
constexpr VkShaderStageFlags kPushStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
}

bool BufferlessPass::Setup(const RendererServices& services, const BufferlessPassConfig& config)
{
    Config = config;
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    Shaders = services.Shaders;
    Pipelines = services.Pipelines;
    if (Device == VK_NULL_HANDLE || Shaders == nullptr || Pipelines == nullptr)
        return false;

    const std::span<const std::uint32_t> vertexSpirv = !Config.VertexSpirv.empty()
        ? Config.VertexSpirv
        : std::span<const std::uint32_t>(kFullscreenVertSpv, kFullscreenVertSpvWordCount);
    VertexShader = Shaders->CreateModuleFromSpirv(vertexSpirv.data(), vertexSpirv.size(), Config.Name);
    FragmentShader =
        Shaders->CreateModuleFromSpirv(Config.FragmentSpirv.data(), Config.FragmentSpirv.size(), Config.Name);

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = kPushStages;
    pushRange.size = Config.PushConstantBytes;

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    if (vkCreatePipelineLayout(Device, &layoutInfo, nullptr, &Layout) != VK_SUCCESS)
        Layout = VK_NULL_HANDLE;
    return Layout != VK_NULL_HANDLE;
}

void BufferlessPass::Teardown()
{
    if (Shaders != nullptr)
    {
        Shaders->Destroy(VertexShader);
        Shaders->Destroy(FragmentShader);
    }
    if (Device != VK_NULL_HANDLE && Layout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(Device, Layout, nullptr);
    *this = BufferlessPass{};
}

bool BufferlessPass::EnsurePipeline(const AttachmentFormatKey& formats)
{
    if (Layout == VK_NULL_HANDLE || formats.Color == VK_FORMAT_UNDEFINED)
        return false;

    return Pipeline.Ensure(formats, [&](std::size_t) {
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
}

void BufferlessPass::Draw(const FrameContext& frame, const VkViewport& viewport, const VkRect2D& scissor,
                          std::span<const std::byte> push)
{
    assert(push.size() == Config.PushConstantBytes);
    if (scissor.extent.width == 0 || scissor.extent.height == 0 || !EnsurePipeline(frame.AttachmentFormats()))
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

    const auto left = static_cast<std::int32_t>(region.Min().X);
    const auto top = static_cast<std::int32_t>(region.Min().Y);
    const std::int32_t right =
        std::min(static_cast<std::int32_t>(frame.TargetExtent.width), static_cast<std::int32_t>(region.Max().X));
    const std::int32_t bottom =
        std::min(static_cast<std::int32_t>(frame.TargetExtent.height), static_cast<std::int32_t>(region.Max().Y));

    VkRect2D scissor{};
    scissor.offset = { left, top };
    scissor.extent = { static_cast<std::uint32_t>(std::max(right - left, 0)),
                       static_cast<std::uint32_t>(std::max(bottom - top, 0)) };
    Draw(frame, ViewportOver(static_cast<float>(left), static_cast<float>(top), width, height), scissor, push);
}
