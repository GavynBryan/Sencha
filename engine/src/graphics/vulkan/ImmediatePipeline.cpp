#include <graphics/vulkan/ImmediatePipeline.h>

#include <volk.h>

#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanFormat.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <render/EyeRelativeViewProjection.h>

#include <array>
#include <cassert>
#include <cstring>

namespace
{
struct ViewPushConstants
{
    Mat4 EyeRelativeViewProjection;
    Vec4 Eye;
    Vec2d ViewportPixels; // viewport size in pixels, for screen-space shaders
};
}

void ImmediateBytePipeline::Setup(const RendererServices& services, ImmediatePipelineConfig config,
                                  std::uint32_t vertexStride)
{
    assert(config.InstanceExpansion == 0 || config.InstanceStride == 0);
    Config = std::move(config);
    VertexStride = vertexStride;
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    Shaders = services.Shaders;
    Pipelines = services.Pipelines;
    Scratch = services.Scratch;
    Buffers = services.Buffers;
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<ImmediateBytePipeline>() : nullptr;

    VertexShader = Shaders->CreateModuleFromSpirv(Config.VertexSpirv, Config.VertexWordCount, Config.VertexName);
    FragmentShader =
        Shaders->CreateModuleFromSpirv(Config.FragmentSpirv, Config.FragmentWordCount, Config.FragmentName);

    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pushConstantRange.size = sizeof(ViewPushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushConstantRange;
    vkCreatePipelineLayout(Device, &layoutInfo, nullptr, &PipelineLayout);
}

void ImmediateBytePipeline::Teardown()
{
    if (Shaders != nullptr)
    {
        Shaders->Destroy(VertexShader);
        Shaders->Destroy(FragmentShader);
    }
    if (Device != VK_NULL_HANDLE && PipelineLayout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(Device, PipelineLayout, nullptr);
    *this = ImmediateBytePipeline{};
}

void ImmediateBytePipeline::Submit(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                                   std::span<const std::byte> vertices, bool onTop)
{
    if (vertices.empty())
        return;
    const auto count = static_cast<std::uint32_t>(vertices.size() / VertexStride);
    if (Config.InstanceExpansion > 0)
        Record(frame, region, camera, vertices, {}, Config.InstanceExpansion, count, onTop);
    else
        Record(frame, region, camera, vertices, {}, count, 1, onTop);
}

void ImmediateBytePipeline::SubmitInstanced(const FrameContext& frame, const Rect2d& region,
                                            const CameraRenderData& camera, std::span<const std::byte> vertices,
                                            std::span<const std::byte> instances, std::uint32_t instanceCount,
                                            bool onTop)
{
    const std::size_t instanceBytes = static_cast<std::size_t>(Config.InstanceStride) * instanceCount;
    if (vertices.empty() || instanceBytes == 0 || instances.size() < instanceBytes)
        return;
    Record(frame, region, camera, vertices, instances.first(instanceBytes),
           static_cast<std::uint32_t>(vertices.size() / VertexStride), instanceCount, onTop);
}

void ImmediateBytePipeline::Record(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                                   std::span<const std::byte> vertices, std::span<const std::byte> instances,
                                   std::uint32_t drawVertices, std::uint32_t drawInstances, bool onTop)
{
    if (PipelineLayout == VK_NULL_HANDLE || Scratch == nullptr || Buffers == nullptr
        || frame.DepthFormat == VK_FORMAT_UNDEFINED)
        return;

    const VkPipeline pipeline = EnsurePipeline(frame, onTop);
    if (pipeline == VK_NULL_HANDLE)
        return;

    const float width = region.Max().X - region.Min().X;
    const float height = region.Max().Y - region.Min().Y;
    if (width <= 1.0f || height <= 1.0f)
        return;

    const std::array<std::span<const std::byte>, 2> streams{ vertices, instances };
    const std::uint32_t streamCount = instances.empty() ? 1 : 2;
    std::array<VkBuffer, 2> buffers{};
    std::array<VkDeviceSize, 2> offsets{};
    for (std::uint32_t stream = 0; stream < streamCount; ++stream)
    {
        const std::span<const std::byte> bytes = streams[stream];
        const auto allocation = Scratch->AllocateVertex(bytes.size(), ScratchTag::ImmediateVertices);
        if (!allocation.IsValid())
        {
            // The scratch error names no caller. Once per failure streak.
            if (Log != nullptr && !LoggedOverflow)
                Log->Error("{}: dropped submission of {} vertices x {} instances ({} bytes) that exceeded frame scratch",
                           Config.VertexName, drawVertices, drawInstances, vertices.size() + instances.size());
            LoggedOverflow = true;
            return;
        }
        std::memcpy(allocation.Mapped, bytes.data(), bytes.size());
        buffers[stream] = Buffers->GetBuffer(allocation.Buffer);
        offsets[stream] = allocation.Offset;
    }
    LoggedOverflow = false;

    const VkViewport viewport = ViewportOver(region.Min().X, region.Min().Y, width, height);
    VkRect2D scissor{};
    scissor.offset = { static_cast<std::int32_t>(region.Min().X), static_cast<std::int32_t>(region.Min().Y) };
    scissor.extent = { static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height) };

    const EyeRelativeView view = MakeEyeRelativeViewProjection(camera);
    const ViewPushConstants push{ view.Matrix, view.Eye, Vec2d{ width, height } };

    vkCmdBindPipeline(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);
    vkCmdBindVertexBuffers(frame.Cmd, 0, streamCount, buffers.data(), offsets.data());
    vkCmdPushConstants(frame.Cmd, PipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    vkCmdDraw(frame.Cmd, drawVertices, drawInstances, 0, 0);
}

void ImmediateBytePipeline::SetCullMode(VkCullModeFlags mode)
{
    if (mode == Config.CullMode)
        return;
    Config.CullMode = mode;
    Pipeline = VK_NULL_HANDLE;
    PipelineOnTop = VK_NULL_HANDLE;
}

std::size_t ImmediateBytePipeline::MaxScratchVerticesPerSubmit() const
{
    return Scratch != nullptr ? static_cast<std::size_t>(Scratch->GetBytesPerFrame() / VertexStride) : 0;
}

VkPipeline ImmediateBytePipeline::EnsurePipeline(const FrameContext& frame, bool onTop)
{
    if (CachedColor != frame.TargetFormat || CachedDepth != frame.DepthFormat || CachedStencil != frame.StencilFormat)
    {
        Pipeline = VK_NULL_HANDLE;
        PipelineOnTop = VK_NULL_HANDLE;
        CachedColor = frame.TargetFormat;
        CachedDepth = frame.DepthFormat;
        CachedStencil = frame.StencilFormat;
    }

    VkPipeline& slot = onTop ? PipelineOnTop : Pipeline;
    if (slot != VK_NULL_HANDLE)
        return slot;

    GraphicsPipelineDesc desc{};
    desc.VertexShader = VertexShader;
    desc.FragmentShader = FragmentShader;
    desc.Layout = PipelineLayout;
    desc.Topology = Config.Topology;
    desc.VertexBindings = { { 0, VertexStride,
                              Config.InstanceExpansion > 0 ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                           : VK_VERTEX_INPUT_RATE_VERTEX } };
    if (Config.InstanceStride > 0)
        desc.VertexBindings.push_back({ 1, Config.InstanceStride, VK_VERTEX_INPUT_RATE_INSTANCE });
    desc.VertexAttributes = Config.Attributes;
    desc.CullMode = Config.CullMode;
    desc.DepthTest = !onTop;
    desc.DepthWrite = Config.DepthWrite;
    desc.DepthCompare = kNearestWins;
    desc.DepthBiasEnable =
        !onTop && (Config.DepthBiasConstantAwayFromEye != 0.0f || Config.DepthBiasSlopeAwayFromEye != 0.0f);
    desc.DepthBiasConstantAwayFromEye = Config.DepthBiasConstantAwayFromEye;
    desc.DepthBiasSlopeAwayFromEye = Config.DepthBiasSlopeAwayFromEye;
    desc.ColorBlend = { Config.Blend };
    if (Config.EncodeForTarget)
        desc.FragmentSpecializationConstants = { ShaderSpecializationConstant{
            .Id = 0, .Value = FormatNeedsShaderEncode(frame.TargetFormat) ? 1u : 0u } };
    desc.ColorFormats = { frame.TargetFormat };
    desc.DepthFormat = frame.DepthFormat;
    desc.StencilFormat = frame.StencilFormat;
    slot = Pipelines->GetGraphicsPipeline(desc);
    return slot;
}
