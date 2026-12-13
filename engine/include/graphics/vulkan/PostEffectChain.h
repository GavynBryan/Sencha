#pragma once

#include <graphics/vulkan/BloomPass.h>
#include <graphics/vulkan/FullscreenPass.h>
#include <graphics/vulkan/OutlineCompositePass.h>
#include <graphics/vulkan/OutputTransformPass.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <render/OutputTransformParams.h>
#include <render/post/PostEffectCatalog.h>
#include <render/post/PostEffectFrame.h>

#include <cstdint>
#include <optional>
#include <vector>

// Runs a frame's post effects over two within-frame planes, with the output
// transform between the scene and display domains. A linear list by design: the
// inputs are the fixed set in post_effect.glsli. When display effects run, the
// frame's outlines are drawn after the transform and before them, so a fade covers
// them too. Screen effects run in a second call, after the application UI.
// Docs: docs/renderer/post-effects.md.
class PostEffectChain
{
public:
    [[nodiscard]] bool Setup(const RendererServices& services, const PostEffectCatalog& catalog);
    void Teardown();

    // After the scene and outside any scope. Publishes what it ended on through
    // frame.ScenePost; an empty frame records nothing and publishes nothing.
    // Asks through frame.ScenePost for the screen source when a screen effect can run.
    void Record(const FrameContext& frame, const PostEffectFrame& effects, const OutputTransformParams& output);

    // In the Screen phase and outside any scope. Runs the frame's screen effects
    // from frame.ScreenSourceBindless, the last of them onto frame.TargetView.
    void RecordScreen(const FrameContext& frame, const PostEffectFrame& effects);

    [[nodiscard]] std::size_t ResidentPlaneCount() const;

private:
    struct CompiledEffect
    {
        PostEffectId Effect;
        ShaderHandle Fragment;
        VkPipeline Pipeline = VK_NULL_HANDLE;
        // A screen effect's pipeline for the presentation it ends on.
        PipelineVariantSet<1, AttachmentFormatKey> OnPresentation;
        // The format its last build failed for, so a broken one is tried once a format.
        VkFormat FailedPresentationFormat = VK_FORMAT_UNDEFINED;
    };
    struct PlaneCursor;

    [[nodiscard]] CompiledEffect* Compile(PostEffectId effect);
    [[nodiscard]] VkPipeline PresentationPipeline(PostEffectId effect, VkFormat format);
    // The last of the frame's screen effects that can draw onto `format`.
    [[nodiscard]] const PostEffectFrameEntry* LastScreenEffect(const PostEffectFrame& effects, VkFormat format);
    [[nodiscard]] std::optional<PlaneCursor> AcquirePlanes(const FrameContext& frame, VkExtent2D extent,
                                                           std::uint32_t input);
    void DrawEffect(const FrameContext& scope, const PostEffectFrame& effects, const PostEffectFrameEntry& entry,
                    VkPipeline pipeline, std::uint32_t input) const;

    const PostEffectCatalog* Catalog = nullptr;
    VulkanShaderCache* Shaders = nullptr;
    FullscreenPass Fullscreen;
    BloomPass Bloom;
    OutputTransformPass Transform;
    OutlineCompositePass Outlines;
    RenderTargetStore Planes;
    RenderTargetId Plane[2];
    RenderTargetId GlowPlane[2];
    std::vector<CompiledEffect> Compiled;
    QuietInterval Quiet;
};
