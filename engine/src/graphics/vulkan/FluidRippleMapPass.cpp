#include <graphics/vulkan/FluidRippleMapPass.h>

#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <graphics/vulkan/VulkanSamplerCache.h>
#include <profiling/RenderInstrumentation.h>
#include <render/FluidRippleMap.h>
#include <shaders/kFluidRippleMapFragSpv.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace
{
// How far a surface leans along each axis of the map, either way, and how far it is lifted. A format
// of three is not one every device can draw to.
constexpr VkFormat kMapFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

// Mirrored by RipplePC in fluid_ripple_map.frag.glsl.
struct RipplePush
{
    MappedFluidRipple Ring;
    float MapMetres = FluidRippleMap::kMetres;
};
static_assert(offsetof(RipplePush, Ring.Shape) == 8);
static_assert(offsetof(RipplePush, MapMetres) == 24);
static_assert(sizeof(RipplePush) == 28);

// The texels along one axis that a ring `reach` metres round touches.
struct TexelRange
{
    std::int32_t First = 0;
    std::uint32_t Count = 0;
};

TexelRange TexelsOf(float centre, float reach)
{
    constexpr float texelsPerMetre = static_cast<float>(FluidRippleMap::kTexels) / FluidRippleMap::kMetres;
    const auto onMap = [](float texel) {
        return std::clamp(texel, 0.0f, static_cast<float>(FluidRippleMap::kTexels));
    };
    const float first = onMap(std::floor((centre - reach) * texelsPerMetre));
    const float end = onMap(std::ceil((centre + reach) * texelsPerMetre));
    return { .First = static_cast<std::int32_t>(first), .Count = static_cast<std::uint32_t>(end - first) };
}

VkRect2D SquareOf(const MappedFluidRipple& ring)
{
    const TexelRange u = TexelsOf(ring.CentreU, ring.Shape.Reach());
    const TexelRange v = TexelsOf(ring.CentreV, ring.Shape.Reach());
    return { .offset = { u.First, v.First }, .extent = { u.Count, v.Count } };
}
} // namespace

bool FluidRippleMapPass::Setup(const RendererServices& services)
{
    Shaders = services.Shaders;
    if (Shaders == nullptr || services.Samplers == nullptr || !Fullscreen.Setup(services, sizeof(RipplePush)))
        return false;
    Fragment = Shaders->CreateModuleFromSpirv(kFluidRippleMapFragSpv, kFluidRippleMapFragSpvWordCount,
                                              "Fluid ripple map fragment");
    Store.Setup(services);
    Image = Store.Create(RenderTargetDesc{ .Extent = { FluidRippleMap::kTexels, FluidRippleMap::kTexels },
                                           .ColorFormat = kMapFormat,
                                           .Read = RenderTargetRead::Bindless,
                                           .Sampler = services.Samplers->GetLinearClamp(),
                                           .DebugName = "fluid_ripple_map",
                                           .Lifetime = RenderTargetLifetime::WithinFrame,
                                           // A surface's vertices go by its height.
                                           .Readers = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT
                                               | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT });
    return EnsurePipeline();
}

void FluidRippleMapPass::Teardown()
{
    Pipeline.Reset();
    Store.Teardown();
    Fullscreen.Teardown();
    if (Shaders != nullptr)
        Shaders->Destroy(Fragment);
    Fragment = {};
    Shaders = nullptr;
}

bool FluidRippleMapPass::EnsurePipeline()
{
    return Pipeline.Ensure(kMapFormat, [&](std::size_t) {
        return Fullscreen.BuildPipeline(Fragment, AttachmentFormatKey{ .Color = kMapFormat }, AdditiveBlend());
    });
}

void FluidRippleMapPass::Record(const RenderFrame& frame, FluidRippleMap& map)
{
    const FrameContext& context = *frame.Backend;
    Store.BeginFrame(context.FrameInFlightIndex);
    if (map.Rings.empty())
    {
        if (Quiet.NoteQuiet())
            Store.Evict(Image);
        return;
    }
    Quiet.NoteUsed();
    const std::optional<RenderTargetView> target = Store.Acquire(Image);
    if (!target || !EnsurePipeline())
        return;

    BeginGpuScope(frame, GpuScope::FluidRipples);
    {
        RenderTargetSession session(context.Cmd, *target);
        RenderScopeDesc desc{};
        desc.Area.extent = target->Extent;
        desc.Color.View = target->ColorView;
        desc.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        desc.ColorFormat = kMapFormat;
        const RenderScope scope(context, desc);
        for (const MappedFluidRipple& ring : map.Rings)
        {
            const RipplePush push{ .Ring = ring };
            Fullscreen.Draw(context.Cmd, target->Extent, SquareOf(ring), Pipeline.Get(0), &push);
        }
    }
    EndGpuScope(frame, GpuScope::FluidRipples);
    map.TextureIndex = target->BindlessIndex;
}
