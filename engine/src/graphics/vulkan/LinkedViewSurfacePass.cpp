#include <graphics/vulkan/LinkedViewSurfacePass.h>

#include <volk.h>

#include <graphics/GpuFrameScratch.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <render/EyeRelativeViewProjection.h>
#include <render/extract/Camera.h>
#include <shaders/kLinkedViewSurfaceFragSpv.h>
#include <shaders/kLinkedViewSurfaceVertSpv.h>

#include <cstddef>
#include <cstring>

static_assert(offsetof(LinkedViewSurfacePushConstants, Eye) == 64);
static_assert(offsetof(LinkedViewSurfacePushConstants, InverseExtent) == 80);
static_assert(sizeof(LinkedViewSurfacePushConstants) == 88);
static_assert(sizeof(LinkedViewSurfacePushConstants) <= kGuaranteedPushConstantBytes);
static_assert(offsetof(LinkedViewSurfaceInstance, Target) == 12);
static_assert(offsetof(LinkedViewSurfaceInstance, Right) == 16);
static_assert(offsetof(LinkedViewSurfaceInstance, Color) == 28);
static_assert(offsetof(LinkedViewSurfaceInstance, Up) == 32);
static_assert(offsetof(LinkedViewSurfaceInstance, Shape) == 44);
static_assert(offsetof(LinkedViewSurfaceInstance, ScreenLine) == 48);

namespace
{
constexpr std::uint32_t kRectangleVertices = 6;
constexpr std::size_t kClampVariant = 0;
constexpr std::size_t kClipVariant = 1;
} // namespace

GraphicsPipelineDesc LinkedViewSurfacePipelineState(LinkedViewSurfaceNearPlane nearPlane)
{
    GraphicsPipelineDesc desc{};
    desc.Topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    desc.CullMode = VK_CULL_MODE_BACK_BIT;
    desc.FrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    desc.DepthClamp = nearPlane == LinkedViewSurfaceNearPlane::Clamp;
    desc.DepthTest = true;
    desc.DepthWrite = true;
    desc.DepthCompare = kNearestWins;
    desc.VertexBindings = { { 0, sizeof(LinkedViewSurfaceInstance), VK_VERTEX_INPUT_RATE_INSTANCE } };
    desc.VertexAttributes = {
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LinkedViewSurfaceInstance, Origin) },
        { 1, 0, VK_FORMAT_R32_UINT, offsetof(LinkedViewSurfaceInstance, Target) },
        { 2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LinkedViewSurfaceInstance, Right) },
        { 3, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(LinkedViewSurfaceInstance, Color) },
        { 4, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LinkedViewSurfaceInstance, Up) },
        { 5, 0, VK_FORMAT_R32_UINT, offsetof(LinkedViewSurfaceInstance, Shape) },
        { 6, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LinkedViewSurfaceInstance, ScreenLine) },
    };
    desc.ColorBlend = { ColorBlendAttachmentDesc{} };
    return desc;
}

void LinkedViewSurfacePass::Setup(const RendererServices& services)
{
    Descriptors = services.Descriptors;
    Buffers = services.Buffers;
    Scratch = services.Scratch;
    Logger* log = services.Logging != nullptr ? &services.Logging->GetLogger<LinkedViewSurfacePass>() : nullptr;
    if (Buffers == nullptr || Scratch == nullptr)
    {
        if (log != nullptr)
            log->Error("Linked view surface pass setup skipped: a backend service is missing; apertures draw nothing");
        return;
    }

    const ShaderPairPipelineConfig shaderPair{
        .Name = "LinkedViews/Surface",
        .VertexSpirv = kLinkedViewSurfaceVertSpv,
        .FragmentSpirv = kLinkedViewSurfaceFragSpv,
        .PushConstantBytes = sizeof(LinkedViewSurfacePushConstants),
    };
    (void)ShaderPair.Setup(services, shaderPair, log);
}

bool LinkedViewSurfacePass::EnsurePipeline(const FrameContext& frame)
{
    if (!ShaderPair.IsReady() || frame.TargetFormat == VK_FORMAT_UNDEFINED
        || frame.DepthFormat == VK_FORMAT_UNDEFINED)
        return false;

    return Variants.Ensure(frame.AttachmentFormats(), [&](std::size_t variant) {
        const bool clamp = variant == kClampVariant;
        return ShaderPair.Build(
            LinkedViewSurfacePipelineState(clamp ? LinkedViewSurfaceNearPlane::Clamp : LinkedViewSurfaceNearPlane::Clip),
            frame.AttachmentFormats(), clamp ? "LinkedViews/Surface" : "LinkedViews/SurfaceClipped");
    });
}

LinkedViewSurfaceDrawResult LinkedViewSurfacePass::Draw(const FrameContext& frame, const CameraRenderData& camera,
                                                        LinkedViewSurfaceNearPlane nearPlane,
                                                        std::span<const LinkedViewSurfaceInstance> surfaces)
{
    LinkedViewSurfaceDrawResult result;
    if (surfaces.empty() || frame.TargetExtent.width == 0 || frame.TargetExtent.height == 0
        || !EnsurePipeline(frame))
        return result;

    const std::uint64_t bytes = surfaces.size_bytes();
    const GpuFrameScratch::Allocation grant = Scratch->AllocateVertex(bytes, ScratchTag::LinkedViewSurfaces);
    if (!grant.IsValid())
        return result;
    std::memcpy(grant.Mapped, surfaces.data(), bytes);

    const VkViewport viewport = ViewportOver(frame.TargetExtent);
    const VkRect2D scissor = ScissorOf(frame);

    LinkedViewSurfacePushConstants push{};
    const EyeRelativeView eyeView = MakeEyeRelativeViewProjection(camera);
    push.EyeRelativeViewProjection = eyeView.Matrix;
    push.Eye = eyeView.Eye;
    push.InverseExtent = Vec2d(1.0f / static_cast<float>(frame.TargetExtent.width),
                               1.0f / static_cast<float>(frame.TargetExtent.height));

    const VkBuffer buffer = Buffers->GetBuffer(grant.Buffer);
    const VkDeviceSize offset = grant.Offset;
    const VkDescriptorSet bindless = Descriptors->GetBindlessSet();
    vkCmdBindPipeline(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      Variants.Get(nearPlane == LinkedViewSurfaceNearPlane::Clamp ? kClampVariant : kClipVariant));
    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ShaderPair.GetLayout(), 1, 1, &bindless, 0,
                            nullptr);
    vkCmdBindVertexBuffers(frame.Cmd, 0, 1, &buffer, &offset);
    ShaderPair.Push(frame.Cmd, std::as_bytes(std::span(&push, 1)));
    vkCmdDraw(frame.Cmd, kRectangleVertices, static_cast<std::uint32_t>(surfaces.size()), 0, 0);
    result.Drawn = static_cast<std::uint32_t>(surfaces.size());
    result.DrawCalls = 1;
    return result;
}

void LinkedViewSurfacePass::Teardown()
{
    Variants.Reset();
    ShaderPair.Teardown();
}
