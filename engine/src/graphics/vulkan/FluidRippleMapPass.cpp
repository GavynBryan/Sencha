#include <graphics/vulkan/FluidRippleMapPass.h>

#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <graphics/vulkan/VulkanSamplerCache.h>
#include <profiling/RenderInstrumentation.h>
#include <shaders/kFluidRippleDipFragSpv.h>
#include <shaders/kFluidRippleMapFragSpv.h>
#include <shaders/kFluidRippleStepFragSpv.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace
{
// How high the surface stands, and how far it moves in a step.
constexpr VkFormat kStateFormat = VK_FORMAT_R16G16_SFLOAT;
// How far it leans along each axis, and how high it stands. A format of three is not one every device
// can draw to.
constexpr VkFormat kMapFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr int kTexelsAcross = static_cast<int>(FluidRippleMap::kTexels);

// Mirrored by StatePC in fluid_ripple_state.glsli.
struct StatePush
{
    Vec2i ToState;
    Vec2i ToMask;
    std::uint32_t State = UINT32_MAX;
    std::uint32_t Mask = UINT32_MAX;
    float Stiffness = 0.0f;
    float YetToMove = 0.0f;
    float Shown = 0.0f;
};
static_assert(offsetof(StatePush, ToMask) == 8);
static_assert(offsetof(StatePush, State) == 16);
static_assert(offsetof(StatePush, Stiffness) == 24);
static_assert(sizeof(StatePush) == 36);

// Mirrored by DipPC in fluid_ripple_dip.frag.glsl.
struct DipPush
{
    Vec2d Centre;
    float Radius = 0.0f;
    float Depth = 0.0f;
};
static_assert(sizeof(DipPush) == 16);

// How far out a dip is drawn, in its own radii: what is left beyond is less than a texel's precision.
constexpr float kDipReach = 3.0f;

// How much of the slope between two texels a step turns into movement: the square of the texels a wave
// crosses in one. Every wave goes as fast as one this long does on deep water.
float StiffnessUnder(float gravity)
{
    constexpr float wave = 1.0f;
    constexpr float perMetrePerSecond =
        static_cast<float>(FluidRippleClock::kStepSeconds) / FluidRippleMap::kTexelMetres;
    const float squaredSpeed = gravity * wave / (2.0f * std::numbers::pi_v<float>);
    // Past a half the steps would grow waves out of nothing.
    return std::min(squaredSpeed * perMetrePerSecond * perMetrePerSecond, 0.45f);
}

// The texels a dip touches, if it touches any.
std::optional<VkRect2D> TexelsOf(const DipPush& dip)
{
    const auto onMap = [](float texel) { return std::clamp(static_cast<int>(texel), 0, kTexelsAcross); };
    const float reach = kDipReach * dip.Radius;
    const Vec2i first(onMap(std::floor(dip.Centre.X - reach)), onMap(std::floor(dip.Centre.Y - reach)));
    const Vec2i end(onMap(std::ceil(dip.Centre.X + reach)), onMap(std::ceil(dip.Centre.Y + reach)));
    if (first.X >= end.X || first.Y >= end.Y)
        return std::nullopt;
    return VkRect2D{ { first.X, first.Y },
                     { static_cast<std::uint32_t>(end.X - first.X), static_cast<std::uint32_t>(end.Y - first.Y) } };
}

// Every texel is drawn, so nothing is loaded.
RenderScopeDesc WholeOf(const RenderTargetView& target, VkFormat format)
{
    RenderScopeDesc desc{};
    desc.Area.extent = target.Extent;
    desc.Color.View = target.ColorView;
    desc.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    desc.ColorFormat = format;
    return desc;
}
} // namespace

bool FluidRippleMapPass::Setup(const RendererServices& services)
{
    Shaders = services.Shaders;
    if (!Mask.Setup(services) || !FromState.Setup(services, sizeof(StatePush)) || !Dips.Setup(services, sizeof(DipPush)))
        return false;
    CreateImages(services);
    return BuildPipelines();
}

bool FluidRippleMapPass::BuildPipelines()
{
    StepFragment = Shaders->CreateModuleFromSpirv(kFluidRippleStepFragSpv, kFluidRippleStepFragSpvWordCount,
                                                  "Fluid ripple step fragment");
    DipFragment = Shaders->CreateModuleFromSpirv(kFluidRippleDipFragSpv, kFluidRippleDipFragSpvWordCount,
                                                 "Fluid ripple dip fragment");
    MapFragment = Shaders->CreateModuleFromSpirv(kFluidRippleMapFragSpv, kFluidRippleMapFragSpvWordCount,
                                                 "Fluid ripple map fragment");
    const AttachmentFormatKey state{ .Color = kStateFormat };
    StepPipeline = FromState.BuildPipeline(StepFragment, state);
    DipPipeline = Dips.BuildPipeline(DipFragment, state, AdditiveBlend());
    MapPipeline = FromState.BuildPipeline(MapFragment, AttachmentFormatKey{ .Color = kMapFormat });
    return StepPipeline != VK_NULL_HANDLE && DipPipeline != VK_NULL_HANDLE && MapPipeline != VK_NULL_HANDLE;
}

void FluidRippleMapPass::CreateImages(const RendererServices& services)
{
    Store.Setup(services);
    RenderTargetDesc desc{ .Extent = { FluidRippleMap::kTexels, FluidRippleMap::kTexels },
                           .ColorFormat = kStateFormat,
                           .Read = RenderTargetRead::Bindless,
                           .Sampler = services.Samplers->GetNearestClamp(),
                           .DebugName = "fluid_ripple_state",
                           .Lifetime = RenderTargetLifetime::WithinFrame };
    for (RenderTargetId& image : StateImages)
        image = Store.Create(desc);
    desc.ColorFormat = kMapFormat;
    desc.Sampler = services.Samplers->GetLinearClamp();
    desc.DebugName = "fluid_ripple_map";
    // A surface's vertices go by its height.
    desc.Readers = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    MapImage = Store.Create(desc);
}

void FluidRippleMapPass::Teardown()
{
    StepPipeline = VK_NULL_HANDLE;
    DipPipeline = VK_NULL_HANDLE;
    MapPipeline = VK_NULL_HANDLE;
    Store.Teardown();
    Dips.Teardown();
    FromState.Teardown();
    Mask.Teardown();
    if (Shaders != nullptr)
        for (ShaderHandle* shader : { &StepFragment, &DipFragment, &MapFragment })
        {
            Shaders->Destroy(*shader);
            *shader = {};
        }
    Shaders = nullptr;
    Clock.Forget();
}

void FluidRippleMapPass::Rest()
{
    if (!Quiet.NoteQuiet())
        return;
    for (const RenderTargetId image : StateImages)
        Store.Evict(image);
    Store.Evict(MapImage);
    Mask.Evict();
    Clock.Forget();
}

std::optional<FluidRippleMapPass::Images> FluidRippleMapPass::AcquireImages()
{
    const std::optional<RenderTargetView> first = Store.Acquire(StateImages[0]);
    const std::optional<RenderTargetView> second = Store.Acquire(StateImages[1]);
    const std::optional<RenderTargetView> map = Store.Acquire(MapImage);
    if (!first || !second || !map)
        return std::nullopt;
    return Images{ .State = { *first, *second }, .Map = *map };
}

void FluidRippleMapPass::Record(const RenderFrame& frame, FluidRippleMap& map)
{
    const FrameContext& context = *frame.Backend;
    Store.BeginFrame(context.FrameInFlightIndex);
    const FluidRippleClock::Owed owed =
        map.IsSeen ? Clock.Advance(map.Seconds, map.Impulses) : FluidRippleClock::Owed{};
    if (owed.Shown <= 0.0f)
    {
        Rest();
        return;
    }
    Quiet.NoteUsed();

    BeginGpuScope(frame, GpuScope::FluidRipples);
    const std::optional<Images> images = AcquireImages();
    // A frame that owes no step shows the last one where it lies.
    const std::optional<FluidRippleMask::View> mask =
        Mask.Cover(context, owed.Steps > 0 ? map.Place : StatePlace, map.Surfaces);
    if (images && mask)
    {
        RunSteps(context, map, owed, *images, *mask);
        DrawMap(context, owed, *images, *mask);
        map.ShowAt(StatePlace);
        map.TextureIndex = images->Map.BindlessIndex;
    }
    else
    {
        Clock.Forget();
    }
    EndGpuScope(frame, GpuScope::FluidRipples);
}

void FluidRippleMapPass::RunSteps(const FrameContext& frame, const FluidRippleMap& map,
                                  const FluidRippleClock::Owed& owed, const Images& images,
                                  const FluidRippleMask::View& mask)
{
    StatePush push{ .ToState = map.Place.Corner - StatePlace.Corner,
                    .ToMask = mask.ToMask,
                    .Mask = mask.TextureIndex,
                    .Stiffness = StiffnessUnder(map.GravityStrength) };
    // From a whole map away StateAt reads nothing, and says still: the images may hold anything yet.
    if (owed.FromStill || !StatePlace.SharesAxesWith(map.Place))
        push.ToState = Vec2i(kTexelsAcross, kTexelsAcross);

    std::int64_t before = owed.Before;
    for (std::int64_t step = owed.Last - owed.Steps + 1; step <= owed.Last; ++step)
    {
        push.State = images.State[Newest].BindlessIndex;
        Newest = 1 - Newest;
        const RenderTargetView& into = images.State[Newest];
        RenderTargetSession session(frame.Cmd, into);
        const RenderScope scope(frame, WholeOf(into, kStateFormat));
        FromState.Draw(frame.Cmd, into.Extent, StepPipeline, &push);
        DrawDips(frame.Cmd, map, before, step);
        push.ToState = Vec2i(0, 0);
        before = step;
    }
    if (owed.Steps > 0)
        StatePlace = map.Place;
}

void FluidRippleMapPass::DrawDips(VkCommandBuffer cmd, const FluidRippleMap& map, std::int64_t before,
                                  std::int64_t step) const
{
    for (const FluidImpulse& impulse : map.Impulses)
    {
        if (!FallsWithin(impulse, before, step))
            continue;
        const FluidDip dip = DipOf(impulse);
        const DipPush push{ .Centre = map.Place.TexelOf(impulse.Centre),
                            .Radius = dip.Radius / FluidRippleMap::kTexelMetres,
                            .Depth = dip.Depth };
        if (const std::optional<VkRect2D> texels = TexelsOf(push))
            Dips.Draw(cmd, { FluidRippleMap::kTexels, FluidRippleMap::kTexels }, *texels, DipPipeline, &push);
    }
}

void FluidRippleMapPass::DrawMap(const FrameContext& frame, const FluidRippleClock::Owed& owed, const Images& images,
                                 const FluidRippleMask::View& mask) const
{
    const StatePush push{ .ToState = Vec2i(0, 0),
                          .ToMask = mask.ToMask,
                          .State = images.State[Newest].BindlessIndex,
                          .Mask = mask.TextureIndex,
                          .YetToMove = 1.0f - owed.Into,
                          .Shown = owed.Shown };
    RenderTargetSession session(frame.Cmd, images.Map);
    const RenderScope scope(frame, WholeOf(images.Map, kMapFormat));
    FromState.Draw(frame.Cmd, images.Map.Extent, MapPipeline, &push);
}
