#include <graphics/vulkan/ParticlePass.h>

#include <volk.h>

#include <graphics/GpuFrameScratch.h>
#include <graphics/RenderFrameHealth.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <render/RenderLight.h>
#include <render/extract/Camera.h>
#include <graphics/vulkan/MeshViewUniforms.h>
#include <shaders/kParticleBillboardFragSpv.h>
#include <shaders/kParticleBillboardVertSpv.h>

#include <cstddef>
#include <cstring>
#include <optional>
#include <span>

static_assert(offsetof(ParticlePushConstants, CameraRight) == 0);
static_assert(offsetof(ParticlePushConstants, CameraUp) == 16);
static_assert(sizeof(ParticlePushConstants) == 32);
static_assert(sizeof(ParticlePushConstants) <= kGuaranteedPushConstantBytes);
static_assert(offsetof(ParticleRenderInstance, HalfSize) == 12);
static_assert(offsetof(ParticleRenderInstance, Color) == 16);
static_assert(offsetof(ParticleRenderInstance, EmissiveShape) == 20);
static_assert(offsetof(ParticleRenderInstance, AxisSoft) == 24);
static_assert(offsetof(ParticleRenderInstance, Appearance) == 28);
static_assert(VulkanDescriptorCache::kBindlessImageCapacity < kParticleNoTexture);

namespace
{
GraphicsPipelineDesc BillboardPipelineState()
{
    GraphicsPipelineDesc state{};
    state.Topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    state.CullMode = VK_CULL_MODE_NONE;
    // Binding 1 reads the same stream one record on: a ribbon joint's next joint.
    state.VertexBindings = { { 0, sizeof(ParticleRenderInstance), VK_VERTEX_INPUT_RATE_INSTANCE },
                             { 1, sizeof(ParticleRenderInstance), VK_VERTEX_INPUT_RATE_INSTANCE } };
    state.VertexAttributes = {
        { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
        { 1, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(ParticleRenderInstance, Color) },
        { 2, 0, VK_FORMAT_R32_UINT, offsetof(ParticleRenderInstance, EmissiveShape) },
        { 3, 0, VK_FORMAT_R32_UINT, offsetof(ParticleRenderInstance, AxisSoft) },
        { 4, 0, VK_FORMAT_R32_UINT, offsetof(ParticleRenderInstance, Appearance) },
        { 5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
        { 6, 1, VK_FORMAT_R8G8B8A8_UNORM, offsetof(ParticleRenderInstance, Color) },
        { 7, 1, VK_FORMAT_R32_UINT, offsetof(ParticleRenderInstance, EmissiveShape) },
        { 8, 1, VK_FORMAT_R32_UINT, offsetof(ParticleRenderInstance, AxisSoft) },
    };
    state.DepthTest = true;
    state.DepthWrite = false;
    state.DepthCompare = kNearestWins;
    ColorBlendAttachmentDesc blend{};
    blend.BlendEnable = true;
    blend.SrcColor = VK_BLEND_FACTOR_ONE;
    blend.DstColor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.SrcAlpha = VK_BLEND_FACTOR_ONE;
    blend.DstAlpha = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    state.ColorBlend = { blend };
    return state;
}
}

void ParticlePass::Setup(const RendererServices& services)
{
    Descriptors = services.Descriptors;
    Buffers = services.Buffers;
    Scratch = services.Scratch;
    Health = services.Health;
    Logger* log = services.Logging != nullptr ? &services.Logging->GetLogger<ParticlePass>() : nullptr;
    if (Buffers == nullptr || Scratch == nullptr)
    {
        if (log != nullptr)
            log->Error("Particle pass setup skipped: a backend service is missing; no particles will draw");
        return;
    }

    const ShaderPairPipelineConfig shaderPair{
        .Name = "Particles/Billboard",
        .VertexSpirv = kParticleBillboardVertSpv,
        .FragmentSpirv = kParticleBillboardFragSpv,
        .PushConstantBytes = sizeof(ParticlePushConstants),
        .PushStages = VK_SHADER_STAGE_VERTEX_BIT,
    };
    if (!ShaderPair.Setup(services, shaderPair, log))
        return;
    Descriptors->RequireFrameUniformRange(sizeof(MeshViewUniforms));

    if (services.Swapchain != nullptr)
        (void)EnsurePipeline(SceneScopeFormats(services));
}

bool ParticlePass::EnsurePipeline(const FrameContext& frame)
{
    if (!ShaderPair.IsReady() || frame.TargetFormat == VK_FORMAT_UNDEFINED
        || frame.DepthFormat == VK_FORMAT_UNDEFINED)
        return false;

    return Pipeline.Ensure(frame.AttachmentFormats(), [&](std::size_t) {
        return ShaderPair.Build(BillboardPipelineState(), frame.AttachmentFormats());
    });
}

ParticleDrawResult ParticlePass::Draw(const FrameContext& frame, const CameraRenderData& camera,
                                      const RenderLightSet& lights, const ParticleRenderFrame& particles)
{
    ParticleDrawResult result;
    const auto wanted = static_cast<std::uint32_t>(particles.Instances.size());
    const auto report = [&] {
        if (Health != nullptr)
            Health->ParticlesDropped += particles.ParticlesOverBudget + (wanted - result.Drawn);
        return result;
    };
    if (wanted == 0 || !EnsurePipeline(frame))
        return report();

    const std::optional<VkDeviceSize> view =
        UploadMeshViewUniforms(*Scratch, ScratchTag::ParticleViewUniforms, MeshViewUniformsOf(frame, camera, lights));
    if (!view.has_value())
        return report();

    // One record past the stream, read as the last record's next and never
    // drawn: every strip's last joint ends it.
    const GpuFrameScratch::ElementAllocation grant =
        Scratch->AllocateVertexElements(wanted + 1, sizeof(ParticleRenderInstance), ScratchTag::ParticleInstances);
    if (!grant.IsValid() || grant.Count < 2)
        return report();
    const std::uint32_t drawn = grant.Count - 1;
    const std::uint32_t first = wanted - drawn;
    const std::size_t bytes = static_cast<std::size_t>(drawn) * sizeof(ParticleRenderInstance);
    std::memcpy(grant.Grant.Mapped, particles.Instances.data() + first, bytes);
    std::memset(static_cast<std::byte*>(grant.Grant.Mapped) + bytes, 0, sizeof(ParticleRenderInstance));
    result.UploadBytes = bytes + sizeof(ParticleRenderInstance);

    const VkViewport viewport = ViewportOver(frame.TargetExtent);
    const VkRect2D scissor = ScissorOf(frame);

    ParticlePushConstants push{};
    push.CameraRight = Vec4(particles.CameraRight.X, particles.CameraRight.Y, particles.CameraRight.Z, 0.0f);
    push.CameraUp = Vec4(particles.CameraUp.X, particles.CameraUp.Y, particles.CameraUp.Z, 0.0f);

    const VkBuffer buffer = Buffers->GetBuffer(grant.Grant.Buffer);
    const VkBuffer buffers[] = { buffer, buffer };
    const VkDeviceSize offsets[] = { grant.Grant.Offset, grant.Grant.Offset + sizeof(ParticleRenderInstance) };
    const VkDescriptorSet sets[] = { Descriptors->GetFrameSet(), Descriptors->GetBindlessSet() };
    const auto viewOffset = static_cast<std::uint32_t>(*view);
    vkCmdBindPipeline(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, Pipeline.Get(0));
    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ShaderPair.GetLayout(), 0, 2, sets, 1,
                            &viewOffset);
    vkCmdBindVertexBuffers(frame.Cmd, 0, 2, buffers, offsets);
    ShaderPair.Push(frame.Cmd, std::as_bytes(std::span(&push, 1)));
    vkCmdDraw(frame.Cmd, 4, drawn, 0, 0);
    result.Drawn = drawn;
    result.DrawCalls = 1;
    return report();
}

void ParticlePass::Teardown()
{
    Pipeline.Reset();
    ShaderPair.Teardown();
}
