#include <graphics/vulkan/LinkedViewSurfacePass.h>

#include <graphics/GpuFrameScratch.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDebugLabels.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanFormat.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <render/EyeRelativeViewProjection.h>
#include <render/extract/Camera.h>
#include <shaders/kLinkedViewSurfaceFragSpv.h>
#include <shaders/kLinkedViewSurfaceVertSpv.h>

#include <cstddef>
#include <cstring>

static_assert(offsetof(LinkedViewSurfacePushConstants, Eye) == 64);
static_assert(offsetof(LinkedViewSurfacePushConstants, InverseExtent) == 80);
static_assert(offsetof(LinkedViewSurfacePushConstants, ArithmeticMargin) == 88);
static_assert(offsetof(LinkedViewSurfacePushConstants, FixedPointMargin) == 92);
static_assert(sizeof(LinkedViewSurfacePushConstants) == 96);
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
    desc.DepthBiasEnable = true;
    // A float depth format scales this term by the primitive's largest depth, unbounded behind the eye.
    desc.DepthBiasConstantAwayFromEye = 0.0f;
    desc.DepthBiasSlopeAwayFromEye = -LinkedViewSurfaceDepthBias::PixelSlopeFraction;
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
    Pipelines = services.Pipelines;
    Shaders = services.Shaders;
    Descriptors = services.Descriptors;
    Buffers = services.Buffers;
    Scratch = services.Scratch;
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<LinkedViewSurfacePass>() : nullptr;
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    if (Device == VK_NULL_HANDLE || Shaders == nullptr || Descriptors == nullptr || Buffers == nullptr
        || Scratch == nullptr)
    {
        if (Log != nullptr)
            Log->Error("Linked view surface pass setup skipped: a backend service is missing; apertures draw nothing");
        return;
    }

    VertexShader = Shaders->CreateModuleFromSpirv(kLinkedViewSurfaceVertSpv, kLinkedViewSurfaceVertSpvWordCount,
                                                  "Linked view surface vertex");
    FragmentShader = Shaders->CreateModuleFromSpirv(kLinkedViewSurfaceFragSpv, kLinkedViewSurfaceFragSpvWordCount,
                                                    "Linked view surface fragment");

    VkPushConstantRange push{};
    push.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    push.offset = 0;
    push.size = sizeof(LinkedViewSurfacePushConstants);
    // Set 0 is never read; it is declared so the bindless array keeps its index.
    const VkDescriptorSetLayout setLayouts[] = { Descriptors->GetFrameSetLayout(), Descriptors->GetBindlessSetLayout() };
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 2;
    layoutInfo.pSetLayouts = setLayouts;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(Device, &layoutInfo, nullptr, &PipelineLayout) != VK_SUCCESS)
    {
        PipelineLayout = VK_NULL_HANDLE;
        if (Log != nullptr)
            Log->Error("Linked view surface pipeline layout creation failed; apertures draw nothing");
    }
}

bool LinkedViewSurfacePass::EnsurePipeline(const FrameContext& frame)
{
    if (PipelineLayout == VK_NULL_HANDLE || frame.TargetFormat == VK_FORMAT_UNDEFINED
        || frame.DepthFormat == VK_FORMAT_UNDEFINED)
        return false;

    return Variants.Ensure(frame.AttachmentFormats(), [&](std::size_t variant) {
        GraphicsPipelineDesc desc = LinkedViewSurfacePipelineState(
            variant == kClampVariant ? LinkedViewSurfaceNearPlane::Clamp : LinkedViewSurfaceNearPlane::Clip);
        desc.VertexShader = VertexShader;
        desc.FragmentShader = FragmentShader;
        desc.Layout = PipelineLayout;
        desc.ColorFormats = { frame.TargetFormat };
        desc.DepthFormat = frame.DepthFormat;
        desc.StencilFormat = frame.StencilFormat;

        const VkPipeline pipeline = Pipelines->GetGraphicsPipeline(desc);
        const char* name = variant == kClampVariant ? "LinkedViews/Surface" : "LinkedViews/SurfaceClipped";
        if (pipeline != VK_NULL_HANDLE)
            VulkanDebugLabels::NameObject(Device, VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<std::uint64_t>(pipeline),
                                          name);
        return pipeline;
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
    push.ArithmeticMargin = LinkedViewSurfaceDepthBias::ArithmeticTermsFraction;
    push.FixedPointMargin = LinkedViewSurfaceDepthBias::FixedPointDepthSteps * FixedPointDepthStep(frame.DepthFormat);

    const VkBuffer buffer = Buffers->GetBuffer(grant.Buffer);
    const VkDeviceSize offset = grant.Offset;
    const VkDescriptorSet bindless = Descriptors->GetBindlessSet();
    vkCmdBindPipeline(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      Variants.Get(nearPlane == LinkedViewSurfaceNearPlane::Clamp ? kClampVariant : kClipVariant));
    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineLayout, 1, 1, &bindless, 0, nullptr);
    vkCmdBindVertexBuffers(frame.Cmd, 0, 1, &buffer, &offset);
    vkCmdPushConstants(frame.Cmd, PipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(frame.Cmd, kRectangleVertices, static_cast<std::uint32_t>(surfaces.size()), 0, 0);
    result.Drawn = static_cast<std::uint32_t>(surfaces.size());
    result.DrawCalls = 1;
    return result;
}

void LinkedViewSurfacePass::Teardown()
{
    if (Shaders != nullptr)
    {
        Shaders->Destroy(VertexShader);
        Shaders->Destroy(FragmentShader);
    }
    VertexShader = {};
    FragmentShader = {};
    Variants.Reset();
    if (PipelineLayout != VK_NULL_HANDLE && Device != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(Device, PipelineLayout, nullptr);
    PipelineLayout = VK_NULL_HANDLE;
    Device = VK_NULL_HANDLE;
}
