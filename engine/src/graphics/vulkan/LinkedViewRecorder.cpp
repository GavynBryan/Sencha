#include <graphics/vulkan/LinkedViewRecorder.h>

#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <graphics/vulkan/VulkanFormat.h>
#include <graphics/vulkan/VulkanSamplerCache.h>

namespace
{
// The scene target's clear: a view whose sky is off shows what the main scene would.
constexpr VkClearValue kViewClear{ .color = { { 0.05f, 0.09f, 0.12f, 1.0f } } };

[[nodiscard]] std::uint64_t DepthTexelBytes(VkFormat format)
{
    switch (format)
    {
    case VK_FORMAT_D16_UNORM:            return 2;
    case VK_FORMAT_D16_UNORM_S8_UINT:    return 4;
    case VK_FORMAT_D24_UNORM_S8_UINT:
    case VK_FORMAT_X8_D24_UNORM_PACK32:
    case VK_FORMAT_D32_SFLOAT:           return 4;
    case VK_FORMAT_D32_SFLOAT_S8_UINT:   return 8;
    default:                             return 0;
    }
}

// R16G16B16A16_SFLOAT.
constexpr std::uint64_t kSceneColorTexelBytes = 8;
} // namespace

void LinkedViewRecorder::Setup(const RendererServices& services)
{
    Services = services;
    SceneFormats = SceneScopeFormats(services);
    Targets.Setup(services);
    Sky.Setup(services);
    Particles.Setup(services);
    ParticleMeshes.Setup(services);
    Surfaces.Setup(services);
}

void LinkedViewRecorder::Teardown()
{
    Surfaces.Teardown();
    ParticleMeshes.Teardown();
    Particles.Teardown();
    Sky.Teardown();
    Targets.Teardown();
    Ids = {};
    Acquired = {};
}

void LinkedViewRecorder::BeginFrame(std::uint32_t frameInFlightIndex)
{
    Targets.BeginFrame(frameInFlightIndex);
    Acquired = {};
}

std::optional<LinkedViewTarget> LinkedViewRecorder::Acquire(std::size_t slot, RenderExtent extent)
{
    if (slot >= Ids.size() || extent.IsEmpty() || SceneFormats.DepthFormat == VK_FORMAT_UNDEFINED)
        return std::nullopt;
    Quiet[slot].NoteUsed();
    if (!Ids[slot].IsValid())
    {
        RenderTargetDesc desc{};
        desc.ColorFormat = kSceneColorFormat;
        desc.DepthFormat = SceneFormats.DepthFormat;
        desc.Read = RenderTargetRead::Bindless;
        desc.Sampler = Services.Samplers->GetLinearClamp();
        desc.DebugName = "linked_view";
        desc.Lifetime = RenderTargetLifetime::WithinFrame;
        Ids[slot] = Targets.Create(desc);
        if (!Ids[slot].IsValid())
            return std::nullopt;
    }
    Targets.SetExtent(Ids[slot], VkExtent2D{ extent.Width, extent.Height });
    Acquired[slot] = Targets.Acquire(Ids[slot]);
    if (!Acquired[slot].has_value() || Acquired[slot]->BindlessIndex == UINT32_MAX)
    {
        Acquired[slot].reset();
        return std::nullopt;
    }
    return LinkedViewTarget{ .Id = Ids[slot],
                             .Extent = RenderExtent{ Acquired[slot]->Extent.width, Acquired[slot]->Extent.height },
                             .Bindless = Acquired[slot]->BindlessIndex };
}

void LinkedViewRecorder::NoteQuiet(std::size_t slot)
{
    if (slot < Ids.size() && Ids[slot].IsValid() && Quiet[slot].NoteQuiet())
        Targets.Evict(Ids[slot]);
}

void LinkedViewRecorder::Record(const FrameContext& frame, std::size_t slot, const LinkedViewDrawInputs& inputs,
                                const std::function<void(const FrameContext&)>& drawMeshes,
                                LinkedViewRecordResult& result)
{
    if (slot >= Acquired.size() || !Acquired[slot].has_value() || inputs.Scissor.IsEmpty())
        return;
    const RenderTargetView& target = *Acquired[slot];

    RenderTargetSession session(frame.Cmd, target.ColorImage, *target.ColorAccess, target.DepthImage,
                                SceneFormats.DepthFormat);
    RenderScopeDesc desc{};
    desc.Area.extent = target.Extent;
    desc.Color = { target.ColorView, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, kViewClear };
    VkClearValue depthClear{};
    depthClear.depthStencil = { 1.0f, 0 };
    desc.Depth = { target.DepthView, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE, depthClear };
    if (SceneFormats.StencilFormat != VK_FORMAT_UNDEFINED)
    {
        desc.Stencil = { target.DepthView, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE, depthClear };
        desc.StencilFormat = SceneFormats.StencilFormat;
    }
    desc.ColorFormat = kSceneColorFormat;
    desc.DepthFormat = SceneFormats.DepthFormat;
    desc.Phase = RenderPhase::Offscreen;
    {
        const RenderScope scope(frame, desc);
        FrameContext view = scope.Context();
        view.Scissor = VkRect2D{ { inputs.Scissor.X, inputs.Scissor.Y }, { inputs.Scissor.Width, inputs.Scissor.Height } };
        if (inputs.SkyEnabled)
            Sky.Draw(view, inputs.InverseSkyViewProjection, inputs.Sky);
        if (inputs.Particles != nullptr && !inputs.Particles->MeshInstances.empty())
            result.ParticleMeshes = ParticleMeshes.Draw(view, inputs.ParticleMeshPush, *inputs.Particles);
        result.Surfaces = Surfaces.Draw(view, inputs.ViewProjection, inputs.Surfaces);
        drawMeshes(view);
        if (inputs.Particles != nullptr && (!inputs.Particles->Instances.empty() || inputs.Particles->ParticlesOverBudget > 0))
            result.Particles = Particles.Draw(view, inputs.ViewProjection, *inputs.Particles);
    }
    session.End();
}

std::size_t LinkedViewRecorder::ResidentTargets() const
{
    return Targets.ResidentCount();
}

std::uint64_t LinkedViewRecorder::TargetBytes(RenderExtent extent) const
{
    return static_cast<std::uint64_t>(extent.Width) * extent.Height
         * (kSceneColorTexelBytes + DepthTexelBytes(SceneFormats.DepthFormat));
}
