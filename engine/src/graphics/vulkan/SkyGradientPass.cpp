#include <graphics/vulkan/SkyGradientPass.h>

#include <graphics/vulkan/DepthState.h>
#include <shaders/kSkyGradientFragSpv.h>
#include <shaders/kSkyGradientVertSpv.h>

#include <cstddef>
#include <span>

static_assert(offsetof(SkyPushConstants, InverseViewProjection) == 0);
static_assert(offsetof(SkyPushConstants, Top) == 64);
static_assert(offsetof(SkyPushConstants, Bottom) == 80);
// The guaranteed minimum push-constant range is 128 bytes, so this fits on any
// conformant device without a capability query.
static_assert(sizeof(SkyPushConstants) == 96);

void SkyGradientPass::Setup(const RendererServices& services)
{
    // Depth testing stays off: the pass runs before anything writes depth, and
    // a host with no depth attachment then needs no second variant.
    BufferlessPassConfig config;
    config.Name = "Sky/Gradient";
    config.VertexSpirv = { kSkyGradientVertSpv, kSkyGradientVertSpvWordCount };
    config.FragmentSpirv = { kSkyGradientFragSpv, kSkyGradientFragSpvWordCount };
    config.PushConstantBytes = sizeof(SkyPushConstants);
    if (!Pass.Setup(services, config))
    {
        if (services.Logging != nullptr)
            services.Logging->GetLogger<SkyGradientPass>().Error(
                "Sky gradient setup failed; the background falls back to the clear color");
        return;
    }

    if (services.Swapchain != nullptr)
        (void)Pass.EnsurePipeline(SceneScopeFormats(services).AttachmentFormats());
}

void SkyGradientPass::Draw(const FrameContext& frame,
                           const Mat4& inverseViewProjection,
                           const SkyGradientParams& sky)
{
    SkyPushConstants push{};
    // Row-major here, column-major in GLSL, same as every other matrix the
    // renderer uploads.
    push.InverseViewProjection = inverseViewProjection.Transposed();
    push.Top = Vec4(sky.Top.X, sky.Top.Y, sky.Top.Z, 1.0f);
    push.Bottom = Vec4(sky.Bottom.X, sky.Bottom.Y, sky.Bottom.Z, 1.0f);

    Pass.Draw(frame, ViewportOver(frame.TargetExtent), ScissorOf(frame), std::as_bytes(std::span{ &push, 1 }));
}
