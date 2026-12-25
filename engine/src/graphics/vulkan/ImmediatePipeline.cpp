#include <graphics/vulkan/ImmediatePipeline.h>

#include <volk.h>

#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/ScissorOver.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanFormat.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <render/EyeRelativeViewProjection.h>

#include <array>
#include <cassert>
#include <cstring>
#include <span>
#include <utility>

namespace
{
struct ViewPushConstants
{
    Mat4 EyeRelativeViewProjection;
    Vec4 Eye;
    Vec2d ViewportPixels; // viewport size in pixels, for screen-space shaders
};
static_assert(sizeof(ViewPushConstants) <= kGuaranteedPushConstantBytes);
}

void ImmediateBytePipeline::Setup(const RendererServices& services, ImmediatePipelineConfig config,
                                  std::uint32_t vertexStride)
{
    assert(config.InstanceExpansion == 0 || config.InstanceStride == 0);
    Config = std::move(config);
    DepthTestedName = std::string(Config.Name) + "/DepthTested";
    OnTopName = std::string(Config.Name) + "/OnTop";
    VertexStride = vertexStride;
    Scratch = services.Scratch;
    Buffers = services.Buffers;
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<ImmediateBytePipeline>() : nullptr;
    const ShaderPairPipelineConfig shaderPair{
        .Name = Config.Name,
        .VertexSpirv = Config.VertexSpirv,
        .FragmentSpirv = Config.FragmentSpirv,
        .PushConstantBytes = sizeof(ViewPushConstants),
        .PushStages = VK_SHADER_STAGE_VERTEX_BIT,
    };
    (void)ShaderPair.Setup(services, shaderPair, Log);
}

void ImmediateBytePipeline::Teardown()
{
    ShaderPair.Teardown();
    *this = ImmediateBytePipeline{};
}

void ImmediateBytePipeline::Submit(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                                   std::span<const std::byte> vertices, bool onTop)
{
    if (!vertices.empty())
        Record(frame, region, camera, vertices, {}, onTop);
}

void ImmediateBytePipeline::SubmitInstanced(const FrameContext& frame, const Rect2d& region,
                                            const CameraRenderData& camera, std::span<const std::byte> vertices,
                                            std::span<const std::byte> instances, std::uint32_t instanceCount,
                                            bool onTop)
{
    const std::size_t instanceBytes = static_cast<std::size_t>(Config.InstanceStride) * instanceCount;
    if (vertices.empty() || instanceBytes == 0 || instances.size() < instanceBytes)
        return;
    Record(frame, region, camera, vertices, instances.first(instanceBytes), onTop);
}

std::uint32_t ElementsPerPrimitive(const ImmediatePipelineConfig& config, std::uint32_t submitted)
{
    if (config.InstanceExpansion > 0)
        return 1;
    if (config.Topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST)
        return 2;
    return config.Topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ? 3 : submitted;
}

ImmediateBytePipeline::Uploaded ImmediateBytePipeline::Upload(std::span<const std::byte> bytes, std::uint32_t stride,
                                                              std::uint32_t group)
{
    const std::uint32_t groupBytes = stride * group;
    const auto groups = static_cast<std::uint32_t>(bytes.size() / groupBytes);
    const auto granted = Scratch->AllocateVertexElements(groups, groupBytes, ScratchTag::ImmediateVertices);
    if (granted.Count > 0 && granted.Count < groups)
        Scratch->CountPartialGrantAsFailure(ScratchTag::ImmediateVertices);
    // The scratch error names no caller.
    if (granted.Count < groups && Overflows.Record(groups - granted.Count) && Log != nullptr)
        Log->Error("{}: drew the first {} of {} primitives; frame scratch had no room for the rest", Config.Name,
                   granted.Count, groups);
    if (granted.Count == 0)
        return {};
    std::memcpy(granted.Grant.Mapped, bytes.data(), std::size_t{ granted.Count } * groupBytes);
    return { Buffers->GetBuffer(granted.Grant.Buffer), granted.Grant.Offset, granted.Count * group };
}

void ImmediateBytePipeline::CloseFrameOfFailures(const FrameContext& frame)
{
    if (frame.Retirement.Current == FrameOfOverflows)
        return;
    FrameOfOverflows = frame.Retirement.Current;
    const auto ended = Overflows.EndPeriod();
    if (ended && Log != nullptr)
        Log->Info("{}: frame scratch has room again, after {} primitives dropped in {} frames", Config.Name,
                  ended->Failures, ended->Periods);
}

void ImmediateBytePipeline::Record(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                                   std::span<const std::byte> vertices, std::span<const std::byte> instances,
                                   bool onTop)
{
    if (!ShaderPair.IsReady() || Scratch == nullptr || Buffers == nullptr)
        return;

    const VkPipeline pipeline = EnsurePipeline(frame, onTop);
    if (pipeline == VK_NULL_HANDLE)
        return;

    const float width = region.Max().X - region.Min().X;
    const float height = region.Max().Y - region.Min().Y;
    if (width <= 1.0f || height <= 1.0f)
        return;

    CloseFrameOfFailures(frame);
    // A mesh drawn many times is drawn whole, and fewer times where not all of them fit.
    const auto submitted = static_cast<std::uint32_t>(vertices.size() / VertexStride);
    const std::uint32_t together = instances.empty() ? ElementsPerPrimitive(Config, submitted) : submitted;
    const Uploaded mesh = Upload(vertices, VertexStride, together);
    if (mesh.Elements == 0)
        return;
    const Uploaded placed = instances.empty() ? Uploaded{ .Elements = 1 } : Upload(instances, Config.InstanceStride, 1);
    if (placed.Elements == 0)
        return;
    const std::array buffers{ mesh.Buffer, placed.Buffer };
    const std::array offsets{ mesh.Offset, placed.Offset };

    const VkViewport viewport = ViewportOver(region.Min().X, region.Min().Y, width, height);
    const VkRect2D scissor = ScissorOver(region, frame.TargetExtent);

    const EyeRelativeView view = MakeEyeRelativeViewProjection(camera);
    const ViewPushConstants push{ view.Matrix, view.Eye, Vec2d{ width, height } };

    vkCmdBindPipeline(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);
    vkCmdBindVertexBuffers(frame.Cmd, 0, instances.empty() ? 1 : 2, buffers.data(), offsets.data());
    ShaderPair.Push(frame.Cmd, push);
    if (Config.InstanceExpansion > 0)
        vkCmdDraw(frame.Cmd, Config.InstanceExpansion, mesh.Elements, 0, 0);
    else
        vkCmdDraw(frame.Cmd, mesh.Elements, placed.Elements, 0, 0);
}

void ImmediateBytePipeline::SetCullMode(VkCullModeFlags mode)
{
    if (mode == Config.CullMode)
        return;
    Config.CullMode = mode;
    DepthTested.Reset();
    OnTop.Reset();
}

VkPipeline ImmediateBytePipeline::EnsurePipeline(const FrameContext& frame, bool onTop)
{
    PipelineVariantSet<1, AttachmentFormatKey>& slot = onTop ? OnTop : DepthTested;
    const char* const name = (onTop ? OnTopName : DepthTestedName).c_str();
    const bool ready = ShaderPair.EnsureVariants(slot, frame.AttachmentFormats(), [&](std::size_t) {
        GraphicsPipelineDesc desc{};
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
        return desc;
    }, std::span(&name, 1));
    return ready ? slot.Get(0) : VK_NULL_HANDLE;
}
