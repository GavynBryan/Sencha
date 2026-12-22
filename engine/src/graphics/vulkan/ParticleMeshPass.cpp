#include <graphics/vulkan/ParticleMeshPass.h>

#include <volk.h>

#include <assets/static_mesh/StaticMeshVertex.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/RenderFrameHealth.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <render/EyeRelativeViewProjection.h>
#include <render/RenderLight.h>
#include <render/extract/Camera.h>
#include <shaders/kParticleMeshFragSpv.h>
#include <shaders/kParticleMeshVertSpv.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>

static_assert(offsetof(ParticleMeshPushConstants, Eye) == 64);
static_assert(offsetof(ParticleMeshPushConstants, AmbientSky) == 80);
static_assert(offsetof(ParticleMeshPushConstants, AmbientGround) == 96);
static_assert(sizeof(ParticleMeshPushConstants) == 112);
static_assert(sizeof(ParticleMeshPushConstants) <= kGuaranteedPushConstantBytes);
static_assert(offsetof(ParticleMeshInstance, Scale) == 12);
static_assert(offsetof(ParticleMeshInstance, Rotation) == 16);
static_assert(offsetof(ParticleMeshInstance, Color) == 24);
static_assert(offsetof(ParticleMeshInstance, EmissiveTexture) == 28);

namespace
{
GraphicsPipelineDesc MeshParticlePipelineState()
{
    GraphicsPipelineDesc state{};
    state.VertexBindings = { { 0, sizeof(StaticMeshVertex), VK_VERTEX_INPUT_RATE_VERTEX },
                             { 1, sizeof(ParticleMeshInstance), VK_VERTEX_INPUT_RATE_INSTANCE } };
    state.VertexAttributes = {
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(StaticMeshVertex, Position) },
        { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(StaticMeshVertex, Normal) },
        { 2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(StaticMeshVertex, Uv0) },
        { 3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
        { 4, 1, VK_FORMAT_R32G32_UINT, offsetof(ParticleMeshInstance, Rotation) },
        { 5, 1, VK_FORMAT_R8G8B8A8_UNORM, offsetof(ParticleMeshInstance, Color) },
        { 6, 1, VK_FORMAT_R32_UINT, offsetof(ParticleMeshInstance, EmissiveTexture) },
    };
    state.FrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.CullMode = VK_CULL_MODE_BACK_BIT;
    state.DepthTest = true;
    state.DepthWrite = true;
    state.DepthCompare = kNearestWins;
    state.ColorBlend = { ColorBlendAttachmentDesc{} };
    return state;
}
}

void ParticleMeshPass::Setup(const RendererServices& services)
{
    Descriptors = services.Descriptors;
    Buffers = services.Buffers;
    Scratch = services.Scratch;
    Health = services.Health;
    Logger* log = services.Logging != nullptr ? &services.Logging->GetLogger<ParticleMeshPass>() : nullptr;
    if (Buffers == nullptr || Scratch == nullptr)
    {
        if (log != nullptr)
            log->Error("Particle mesh pass setup skipped: a backend service is missing; no mesh particles will draw");
        return;
    }

    const ShaderPairPipelineConfig shaderPair{
        .Name = "Particles/Mesh",
        .VertexSpirv = kParticleMeshVertSpv,
        .FragmentSpirv = kParticleMeshFragSpv,
        .PushConstantBytes = sizeof(ParticleMeshPushConstants),
    };
    if (ShaderPair.Setup(services, shaderPair, log) && services.Swapchain != nullptr)
        (void)EnsurePipeline(SceneScopeFormats(services));
}

bool ParticleMeshPass::EnsurePipeline(const FrameContext& frame)
{
    if (!ShaderPair.IsReady() || frame.TargetFormat == VK_FORMAT_UNDEFINED
        || frame.DepthFormat == VK_FORMAT_UNDEFINED)
        return false;

    return Pipeline.Ensure(frame.AttachmentFormats(), [&](std::size_t) {
        return ShaderPair.Build(MeshParticlePipelineState(), frame.AttachmentFormats());
    });
}

ParticleMeshDrawResult ParticleMeshPass::Draw(const FrameContext& frame, const CameraRenderData& camera,
                                              const RenderLightSet& lights, const ParticleRenderFrame& particles)
{
    ParticleMeshDrawResult result;
    const auto wanted = static_cast<std::uint32_t>(particles.MeshInstances.size());
    const auto report = [&] {
        if (Health != nullptr)
            Health->ParticlesDropped += particles.MeshParticlesOverBudget + particles.MeshParticlesUnresolved
                                      + (wanted - result.Drawn);
        return result;
    };
    if (wanted == 0 || !EnsurePipeline(frame))
        return report();

    const GpuFrameScratch::ElementAllocation grant =
        Scratch->AllocateVertexElements(wanted, sizeof(ParticleMeshInstance), ScratchTag::ParticleMeshInstances);
    if (!grant.IsValid())
        return report();
    const std::uint32_t dropped = wanted - grant.Count;
    result.UploadBytes = static_cast<std::uint64_t>(grant.Count) * sizeof(ParticleMeshInstance);
    std::memcpy(grant.Grant.Mapped, particles.MeshInstances.data() + dropped,
                static_cast<std::size_t>(result.UploadBytes));

    const VkViewport viewport = ViewportOver(frame.TargetExtent);
    const VkRect2D scissor = ScissorOf(frame);

    const EyeRelativeView eyeView = MakeEyeRelativeViewProjection(camera);
    const ParticleMeshPushConstants push{
        .EyeRelativeViewProjection = eyeView.Matrix,
        .Eye = eyeView.Eye,
        .AmbientSky = Vec4(lights.AmbientSky.X, lights.AmbientSky.Y, lights.AmbientSky.Z, 0.0f),
        .AmbientGround =
            Vec4(lights.AmbientGround.X, lights.AmbientGround.Y, lights.AmbientGround.Z, lights.MinAmbient),
    };
    const VkBuffer instances = Buffers->GetBuffer(grant.Grant.Buffer);
    const VkDeviceSize offset = grant.Grant.Offset;
    const VkDescriptorSet bindless = Descriptors->GetBindlessSet();
    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ShaderPair.GetLayout(), 1, 1, &bindless, 0,
                            nullptr);
    ShaderPair.Push(frame.Cmd, std::as_bytes(std::span(&push, 1)));
    // Binding 1 is the instance stream; the submitter binds each mesh at binding 0.
    vkCmdBindVertexBuffers(frame.Cmd, 1, 1, &instances, &offset);
    Submitter.Invalidate();
    for (const ParticleMeshDraw& run : particles.MeshDraws)
    {
        // Instances are numbered from the stream's first kept one.
        const std::uint32_t first = std::max(run.FirstInstance, dropped);
        const std::uint32_t end = run.FirstInstance + run.InstanceCount;
        const MeshDrawCommand draw{ .Pipeline = Pipeline.Get(0),
                                    .VertexBuffer = Buffers->GetBuffer(run.VertexBuffer),
                                    .IndexBuffer = Buffers->GetBuffer(run.IndexBuffer),
                                    .IndexCount = run.IndexCount,
                                    .InstanceCount = end > first ? end - first : 0,
                                    .FirstInstance = first - dropped };
        if (draw.InstanceCount == 0 || draw.VertexBuffer == VK_NULL_HANDLE || draw.IndexBuffer == VK_NULL_HANDLE)
            continue;
        Submitter.Submit(frame.Cmd, draw);
        result.Drawn += draw.InstanceCount;
        ++result.DrawCalls;
    }
    return report();
}

void ParticleMeshPass::Teardown()
{
    Pipeline.Reset();
    ShaderPair.Teardown();
}
