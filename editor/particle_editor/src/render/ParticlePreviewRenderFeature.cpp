#include "render/ParticlePreviewRenderFeature.h"

bool ParticlePreviewRenderFeature::Setup(const RenderFeatureServices& services)
{
    Picture.Setup(*services.Backend, "particle_preview");
    Pass.Setup(*services.Backend);
    MeshPass.Setup(*services.Backend);
    WideLines.Setup(*services.Backend);
    return true;
}

void ParticlePreviewRenderFeature::Teardown()
{
    WideLines.Teardown();
    MeshPass.Teardown();
    Pass.Teardown();
    Picture.Teardown();
}

void ParticlePreviewRenderFeature::OnDraw(const RenderFrame& renderFrame)
{
    const FrameContext& frame = *renderFrame.Backend;
    const std::optional<RenderTargetView> target = Picture.Begin(frame);
    if (!target)
        return;
    const VkClearColorValue clear{ { Backdrop, Backdrop * 1.1f, Backdrop * 1.4f, 1.0f } };
    Picture.Draw(frame, *target, clear, [&](const FrameContext& rendering) {
        const Rect2d region(0.0f, 0.0f, static_cast<float>(target->Extent.width),
                            static_cast<float>(target->Extent.height));
        WideLines.Submit(rendering, region, Camera, Marks, /*onTop*/ false, "ParticlePreview.marks");
        // The preview has no scene light: a fixed hemisphere, sky above and ground below.
        const ParticleMeshPushConstants ambient{ .ViewProjection = Camera.ViewProjection,
                                                 .AmbientSky = Vec4(0.62f, 0.66f, 0.75f, 0.0f),
                                                 .AmbientGround = Vec4(0.24f, 0.22f, 0.2f, 0.0f) };
        (void)MeshPass.Draw(rendering, ambient, Frame);
        (void)Pass.Draw(rendering, Camera.ViewProjection, Frame);
    });
}
