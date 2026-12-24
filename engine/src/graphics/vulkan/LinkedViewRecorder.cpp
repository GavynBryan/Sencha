#include <graphics/vulkan/LinkedViewRecorder.h>

#include <graphics/vulkan/SceneViewScope.h>
#include <graphics/vulkan/VulkanFormat.h>
#include <graphics/vulkan/VulkanSamplerCache.h>

namespace
{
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
}

void LinkedViewRecorder::Teardown()
{
    Targets.Teardown();
    Ids = {};
    Acquired = {};
    Quiet = {};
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
        RenderTargetDesc desc = MakeSceneViewTargetDesc(SceneFormats, "linked_view");
        desc.Read = RenderTargetRead::Bindless;
        desc.Sampler = Services.Samplers->GetLinearClamp();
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

void LinkedViewRecorder::Record(const FrameContext& frame, std::size_t slot, const PixelRect& scissor,
                                const std::function<void(const FrameContext&)>& draw)
{
    if (slot >= Acquired.size() || !Acquired[slot].has_value())
        return;
    const VkRect2D area{ { scissor.X, scissor.Y }, { scissor.Width, scissor.Height } };
    RecordSceneView(frame, *Acquired[slot], SceneFormats, area, draw);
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
