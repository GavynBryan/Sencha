#include <graphics/vulkan/PostEffectChain.h>

#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <graphics/vulkan/VulkanSamplerCache.h>
#include <graphics/vulkan/VulkanSwapchainService.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <optional>

namespace
{
// Frames of nothing active before the planes go, so an effect that pulses does
// not reallocate them each time.

// Mirrored by the push block in post_effect.glsli.
struct PostEffectPush
{
    std::uint32_t SceneIndex = UINT32_MAX;
    std::uint32_t DepthIndex = UINT32_MAX;
    std::uint32_t MaskIndex = UINT32_MAX;
    std::uint32_t Pad = 0;
    float TexelSize[2]{};
    float WallSeconds = 0.0f;
    float Weight = 0.0f;
    std::array<float, kPostEffectParamCount> Params{};
};
static_assert(sizeof(PostEffectPush) == 96);
// The guaranteed minimum push-constant range.
static_assert(sizeof(PostEffectPush) <= 128);
}

bool PostEffectChain::Setup(const RendererServices& services, const PostEffectCatalog& catalog)
{
    Catalog = &catalog;
    Shaders = services.Shaders;
    if (Shaders == nullptr || !Fullscreen.Setup(services, sizeof(PostEffectPush)) || !Bloom.Setup(services)
        || !Transform.Setup(services) || !Outlines.Setup(services))
        return false;

    Planes.Setup(services);
    RenderTargetDesc plane{};
    plane.ColorFormat = kSceneColorFormat;
    plane.Read = RenderTargetRead::Bindless;
    plane.Sampler = services.Samplers->GetLinearClamp();
    plane.DebugName = "post_effect_plane";
    plane.Lifetime = RenderTargetLifetime::WithinFrame;
    Plane[0] = Planes.Create(plane);
    Plane[1] = Planes.Create(plane);
    plane.DebugName = "bloom_plane";
    GlowPlane[0] = Planes.Create(plane);
    GlowPlane[1] = Planes.Create(plane);
    // Every effect compiles here rather than on the frame it first has weight,
    // which for a game's death or fade is the frame a hitch would be seen.
    const VkFormat swapchainFormat = services.Swapchain != nullptr
        ? services.Swapchain->GetFormat()
        : VK_FORMAT_UNDEFINED;
    for (std::uint32_t id = 1; id <= catalog.Count(); ++id)
    {
        const PostEffectId effect{ id };
        (void)Compile(effect);
        const PostEffectType* type = catalog.Get(effect);
        if (type != nullptr && type->Domain == PostEffectDomain::Screen && swapchainFormat != VK_FORMAT_UNDEFINED)
            (void)PresentationPipeline(effect, swapchainFormat);
    }
    return true;
}

void PostEffectChain::Teardown()
{
    Planes.Teardown();
    for (CompiledEffect& effect : Compiled)
        if (Shaders != nullptr)
            Shaders->Destroy(effect.Fragment);
    Compiled.clear();
    Outlines.Teardown();
    Transform.Teardown();
    Bloom.Teardown();
    Fullscreen.Teardown();
    Shaders = nullptr;
    Catalog = nullptr;
}

PostEffectChain::CompiledEffect* PostEffectChain::Compile(PostEffectId effect)
{
    // A failed compile is kept too, so a broken shader is tried once rather than every frame.
    const auto known = std::ranges::find_if(Compiled, [&](const CompiledEffect& c) { return c.Effect == effect; });
    if (known != Compiled.end())
        return known->Pipeline != VK_NULL_HANDLE ? &*known : nullptr;

    const PostEffectType* type = Catalog != nullptr ? Catalog->Get(effect) : nullptr;
    if (type == nullptr || type->Kind != PostEffectKind::Shader)
        return nullptr;
    const ShaderHandle fragment = Shaders->CreateModuleFromSpirv(
        type->FragmentSpirv.data(), type->FragmentSpirv.size(), type->Name.c_str());
    const VkPipeline pipeline = Fullscreen.BuildPipeline(fragment, AttachmentFormatKey{ .Color = kSceneColorFormat });
    if (pipeline == VK_NULL_HANDLE)
    {
        Shaders->Destroy(fragment);
        Compiled.push_back({ .Effect = effect, .Fragment = {}, .Pipeline = VK_NULL_HANDLE, .OnPresentation = {} });
        return nullptr;
    }
    Compiled.push_back({ .Effect = effect, .Fragment = fragment, .Pipeline = pipeline, .OnPresentation = {} });
    return &Compiled.back();
}

VkPipeline PostEffectChain::PresentationPipeline(PostEffectId effect, VkFormat format)
{
    CompiledEffect* compiled = Compile(effect);
    if (compiled == nullptr || compiled->FailedPresentationFormat == format)
        return VK_NULL_HANDLE;
    const AttachmentFormatKey formats{ .Color = format };
    const bool built = compiled->OnPresentation.Ensure(
        formats, [&](std::size_t) { return Fullscreen.BuildPipeline(compiled->Fragment, formats); });
    if (!built)
    {
        compiled->FailedPresentationFormat = format;
        return VK_NULL_HANDLE;
    }
    compiled->FailedPresentationFormat = VK_FORMAT_UNDEFINED;
    return compiled->OnPresentation.Get(0);
}

const PostEffectFrameEntry* PostEffectChain::LastScreenEffect(const PostEffectFrame& effects, VkFormat format)
{
    const PostEffectFrameEntry* last = nullptr;
    for (const PostEffectFrameEntry& entry : effects.Entries)
        if (entry.Domain == PostEffectDomain::Screen && PresentationPipeline(entry.Effect, format) != VK_NULL_HANDLE)
            last = &entry;
    return last;
}

// The chain's two planes for one run of effects: each draw reads `Input` and
// writes the other plane, which becomes the input.
struct PostEffectChain::PlaneCursor
{
    std::array<RenderTargetView, 2> Planes;
    std::uint32_t Input = UINT32_MAX;
    std::size_t Target = 0;

    // `sceneDepth` attaches the scene's depth, read only, for a draw that tests against it.
    template <typename Draw>
    void DrawInto(const FrameContext& frame, const Draw& draw, bool sceneDepth = false)
    {
        const RenderTargetView& plane = Planes[Target];
        {
            RenderTargetSession session(frame.Cmd, plane);
            RenderScopeDesc desc{};
            desc.Area.extent = plane.Extent;
            desc.Color.View = plane.ColorView;
            desc.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            desc.ColorFormat = kSceneColorFormat;
            if (sceneDepth && frame.DepthView != VK_NULL_HANDLE)
            {
                desc.Depth.View = frame.DepthView;
                desc.Depth.LoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                desc.Depth.StoreOp = VK_ATTACHMENT_STORE_OP_NONE;
                desc.DepthFormat = frame.DepthFormat;
                if (frame.StencilFormat != VK_FORMAT_UNDEFINED)
                {
                    desc.Stencil.View = frame.DepthView;
                    desc.Stencil.LoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    desc.Stencil.StoreOp = VK_ATTACHMENT_STORE_OP_NONE;
                    desc.StencilFormat = frame.StencilFormat;
                }
            }
            desc.Phase = frame.Phase;
            const RenderScope scope(frame, desc);
            draw(scope.Context());
        }
        Input = plane.BindlessIndex;
        Target ^= 1u;
    }
};

// A failed plane degrades to fewer effects rather than an illegal frame.
std::optional<PostEffectChain::PlaneCursor> PostEffectChain::AcquirePlanes(const FrameContext& frame, VkExtent2D extent,
                                                                           std::uint32_t input)
{
    Planes.BeginFrame(frame.FrameInFlightIndex);
    PlaneCursor cursor;
    cursor.Input = input;
    for (std::size_t i = 0; i < 2; ++i)
    {
        Planes.SetExtent(Plane[i], extent);
        const std::optional<RenderTargetView> view = Planes.Acquire(Plane[i]);
        if (!view.has_value())
            return std::nullopt;
        cursor.Planes[i] = *view;
    }
    return cursor;
}

void PostEffectChain::DrawEffect(const FrameContext& scope, const PostEffectFrame& effects,
                                 const PostEffectFrameEntry& entry, VkPipeline pipeline, std::uint32_t input) const
{
    PostEffectPush push{};
    push.SceneIndex = input;
    push.TexelSize[0] = 1.0f / static_cast<float>(scope.TargetExtent.width);
    push.TexelSize[1] = 1.0f / static_cast<float>(scope.TargetExtent.height);
    push.WallSeconds = effects.WallSeconds;
    push.Weight = entry.Weight;
    push.Params = entry.Params;
    Fullscreen.Draw(scope.Cmd, scope.TargetExtent, pipeline, &push);
}

std::size_t PostEffectChain::ResidentPlaneCount() const
{
    std::size_t resident = 0;
    for (const RenderTargetId id : { Plane[0], Plane[1], GlowPlane[0], GlowPlane[1] })
        resident += Planes.HoldsImages(id) ? 1u : 0u;
    return resident;
}

void PostEffectChain::Record(const FrameContext& frame, const PostEffectFrame& effects,
                             const OutputTransformParams& output)
{
    const bool anyOnScene = std::ranges::any_of(effects.Entries, [](const PostEffectFrameEntry& entry) {
        return entry.Domain != PostEffectDomain::Screen;
    });
    if (anyOnScene)
        Quiet.NoteUsed();
    else if (Quiet.NoteQuiet())
        for (const RenderTargetId id : { Plane[0], Plane[1], GlowPlane[0], GlowPlane[1] })
            Planes.Evict(id);
    if (frame.ScenePost == nullptr)
        return;
    frame.ScenePost->ScreenSourceWanted = LastScreenEffect(effects, frame.TargetFormat) != nullptr;
    if (!anyOnScene || frame.SceneColorBindless == UINT32_MAX)
        return;
    std::optional<PlaneCursor> planes = AcquirePlanes(frame, frame.SceneExtent, frame.SceneColorBindless);
    if (!planes.has_value())
        return;

    const auto runBloom = [&](const PostEffectFrameEntry& entry) {
        std::array<RenderTargetView, 2> glow;
        for (std::size_t i = 0; i < 2; ++i)
        {
            Planes.SetExtent(GlowPlane[i], { std::max(1u, frame.SceneExtent.width / 4),
                                             std::max(1u, frame.SceneExtent.height / 4) });
            const std::optional<RenderTargetView> view = Planes.Acquire(GlowPlane[i]);
            if (!view.has_value())
                return;
            glow[i] = *view;
        }
        const BloomParams params{ .Threshold = entry.Params[0],
                                  .Intensity = entry.Params[1] * entry.Weight,
                                  .Radius = entry.Params[2] };
        Bloom.Blur(frame, planes->Input, frame.SceneExtent, glow[0], glow[1], params);
        const std::uint32_t scene = planes->Input;
        planes->DrawInto(frame, [&](const FrameContext& context) {
            Bloom.Composite(context, glow[0].BindlessIndex, scene, params.Intensity);
        });
    };

    const auto runEffect = [&](const PostEffectFrameEntry& entry) {
        const PostEffectType* type = Catalog != nullptr ? Catalog->Get(entry.Effect) : nullptr;
        if (type != nullptr && type->Kind == PostEffectKind::Bloom)
            return runBloom(entry);
        const CompiledEffect* compiled = Compile(entry.Effect);
        if (compiled == nullptr)
            return;
        const std::uint32_t input = planes->Input;
        planes->DrawInto(frame, [&](const FrameContext& context) {
            DrawEffect(context, effects, entry, compiled->Pipeline, input);
        });
    };

    for (const PostEffectFrameEntry& entry : effects.Entries)
        if (entry.Domain == PostEffectDomain::Scene)
            runEffect(entry);

    const bool anyDisplay = std::ranges::any_of(effects.Entries, [](const PostEffectFrameEntry& entry) {
        return entry.Domain == PostEffectDomain::Display;
    });
    if (anyDisplay)
    {
        const bool outlined = frame.ScenePost->OutlineMaskBindless != UINT32_MAX;
        const std::uint32_t input = planes->Input;
        planes->DrawInto(
            frame,
            [&](const FrameContext& context) {
                FrameContext source = context;
                source.SceneColorBindless = input;
                source.ScenePost = nullptr;
                Transform.Draw(source, output);
                FrameContext outlines = context;
                outlines.ScenePost = frame.ScenePost;
                Outlines.Draw(outlines);
            },
            outlined);
        frame.ScenePost->TransformApplied = true;
        // Drawn here, under the display effects; the output pass must not draw them again.
        frame.ScenePost->OutlineMaskBindless = UINT32_MAX;
        for (const PostEffectFrameEntry& entry : effects.Entries)
            if (entry.Domain == PostEffectDomain::Display)
                runEffect(entry);
    }
    frame.ScenePost->PresentColorBindless = planes->Input;
}

void PostEffectChain::RecordScreen(const FrameContext& frame, const PostEffectFrame& effects)
{
    const PostEffectFrameEntry* last = LastScreenEffect(effects, frame.TargetFormat);
    assert((last != nullptr) == (frame.ScreenSourceBindless != UINT32_MAX)
           && "the screen source is asked for exactly when a screen effect can draw it");
    if (last == nullptr || frame.ScreenSourceBindless == UINT32_MAX || frame.TargetView == VK_NULL_HANDLE)
        return;

    std::uint32_t input = frame.ScreenSourceBindless;
    const auto runsEarlier = [&](const PostEffectFrameEntry& entry) {
        return &entry < last && entry.Domain == PostEffectDomain::Screen && Compile(entry.Effect) != nullptr;
    };
    if (std::ranges::any_of(effects.Entries, runsEarlier))
    {
        Quiet.NoteUsed();
        if (std::optional<PlaneCursor> planes = AcquirePlanes(frame, frame.TargetExtent, input))
        {
            for (const PostEffectFrameEntry& entry : effects.Entries)
            {
                if (!runsEarlier(entry))
                    continue;
                const std::uint32_t source = planes->Input;
                planes->DrawInto(frame, [&](const FrameContext& context) {
                    DrawEffect(context, effects, entry, Compile(entry.Effect)->Pipeline, source);
                });
            }
            input = planes->Input;
        }
    }

    RenderScopeDesc desc{};
    desc.Area.extent = frame.TargetExtent;
    desc.Color.View = frame.TargetView;
    desc.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    desc.ColorFormat = frame.TargetFormat;
    desc.Phase = RenderPhase::Screen;
    const RenderScope scope(frame, desc);
    DrawEffect(scope.Context(), effects, *last, PresentationPipeline(last->Effect, frame.TargetFormat), input);
}
