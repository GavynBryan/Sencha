#include <graphics/vulkan/ParticleMeshPass.h>

#include <volk.h>

#include <assets/static_mesh/StaticMeshVertex.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/RenderFrameHealth.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDebugLabels.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <render/EyeRelativeViewProjection.h>
#include <render/RenderLight.h>
#include <render/extract/Camera.h>
#include <shaders/kParticleMeshFragSpv.h>
#include <shaders/kParticleMeshVertSpv.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

static_assert(offsetof(ParticleMeshPushConstants, Eye) == 64);
static_assert(offsetof(ParticleMeshPushConstants, AmbientSky) == 80);
static_assert(offsetof(ParticleMeshPushConstants, AmbientGround) == 96);
static_assert(sizeof(ParticleMeshPushConstants) == 112);
static_assert(sizeof(ParticleMeshPushConstants) <= kGuaranteedPushConstantBytes);
static_assert(offsetof(ParticleMeshInstance, Scale) == 12);
static_assert(offsetof(ParticleMeshInstance, Rotation) == 16);
static_assert(offsetof(ParticleMeshInstance, Color) == 24);
static_assert(offsetof(ParticleMeshInstance, EmissiveTexture) == 28);

void ParticleMeshPass::Setup(const RendererServices& services)
{
    Pipelines = services.Pipelines;
    Shaders = services.Shaders;
    Descriptors = services.Descriptors;
    Buffers = services.Buffers;
    Scratch = services.Scratch;
    Health = services.Health;
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<ParticleMeshPass>() : nullptr;
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    if (Device == VK_NULL_HANDLE || Shaders == nullptr || Descriptors == nullptr || Buffers == nullptr
        || Scratch == nullptr)
    {
        if (Log != nullptr)
            Log->Error("Particle mesh pass setup skipped: a backend service is missing; no mesh particles will draw");
        return;
    }

    VertexShader =
        Shaders->CreateModuleFromSpirv(kParticleMeshVertSpv, kParticleMeshVertSpvWordCount, "Particle mesh vertex");
    FragmentShader =
        Shaders->CreateModuleFromSpirv(kParticleMeshFragSpv, kParticleMeshFragSpvWordCount, "Particle mesh fragment");

    VkPushConstantRange push{};
    push.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    push.offset = 0;
    push.size = sizeof(ParticleMeshPushConstants);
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
            Log->Error("Particle mesh pipeline layout creation failed; no mesh particles will draw");
        return;
    }

    if (services.Swapchain != nullptr)
        (void)EnsurePipeline(SceneScopeFormats(services));
}

bool ParticleMeshPass::EnsurePipeline(const FrameContext& frame)
{
    if (PipelineLayout == VK_NULL_HANDLE || frame.TargetFormat == VK_FORMAT_UNDEFINED
        || frame.DepthFormat == VK_FORMAT_UNDEFINED)
        return false;

    return Pipeline.Ensure(frame.AttachmentFormats(), [&](std::size_t) {
        GraphicsPipelineDesc desc{};
        desc.VertexShader = VertexShader;
        desc.FragmentShader = FragmentShader;
        desc.Layout = PipelineLayout;
        desc.VertexBindings = { { 0, sizeof(StaticMeshVertex), VK_VERTEX_INPUT_RATE_VERTEX },
                                { 1, sizeof(ParticleMeshInstance), VK_VERTEX_INPUT_RATE_INSTANCE } };
        desc.VertexAttributes = {
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(StaticMeshVertex, Position) },
            { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(StaticMeshVertex, Normal) },
            { 2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(StaticMeshVertex, Uv0) },
            { 3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
            { 4, 1, VK_FORMAT_R32G32_UINT, offsetof(ParticleMeshInstance, Rotation) },
            { 5, 1, VK_FORMAT_R8G8B8A8_UNORM, offsetof(ParticleMeshInstance, Color) },
            { 6, 1, VK_FORMAT_R32_UINT, offsetof(ParticleMeshInstance, EmissiveTexture) },
        };
        desc.FrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        desc.CullMode = VK_CULL_MODE_BACK_BIT;
        desc.DepthTest = true;
        desc.DepthWrite = true;
        desc.DepthCompare = kNearestWins;
        desc.ColorBlend = { ColorBlendAttachmentDesc{} };
        desc.ColorFormats = { frame.TargetFormat };
        desc.DepthFormat = frame.DepthFormat;
        desc.StencilFormat = frame.StencilFormat;

        const VkPipeline pipeline = Pipelines->GetGraphicsPipeline(desc);
        if (pipeline != VK_NULL_HANDLE)
            VulkanDebugLabels::NameObject(Device, VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<std::uint64_t>(pipeline),
                                          "Particles/Mesh");
        return pipeline;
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
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineLayout, 1, 1, &bindless, 0, nullptr);
    vkCmdPushConstants(frame.Cmd, PipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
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
    if (Shaders != nullptr)
    {
        Shaders->Destroy(VertexShader);
        Shaders->Destroy(FragmentShader);
    }
    VertexShader = {};
    FragmentShader = {};
    Pipeline.Reset();
    if (PipelineLayout != VK_NULL_HANDLE && Device != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(Device, PipelineLayout, nullptr);
    PipelineLayout = VK_NULL_HANDLE;
    Device = VK_NULL_HANDLE;
}
