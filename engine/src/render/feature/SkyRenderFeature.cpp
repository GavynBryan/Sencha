#include <render/feature/SkyRenderFeature.h>

#include <render/CameraProjection.h>

SkyRenderFeature::SkyRenderFeature(const RenderViewFrame& view)
    : View(view)
{
}

bool SkyRenderFeature::Setup(const RenderFeatureServices& services)
{
    Pass.Setup(*services.Backend);
    // A background that fails to compile leaves the host's clear showing, which
    // is what shipped before this feature existed. That is a degraded frame,
    // not an illegal one, so the feature stays registered.
    return true;
}

void SkyRenderFeature::OnDraw(const RenderFrame& frame)
{
    SceneViewDraws draws;
    RecordView(frame, kMainRenderView, View, draws);
}

void SkyRenderFeature::RecordView(const RenderFrame& frame, std::size_t, const RenderViewFrame& view,
                                  SceneViewDraws& draws)
{
    if (!view.Lights.SkyEnabled)
        return;
    Pass.Draw(*frame.Backend, MakeInverseSkyViewProjection(view.Camera.View, view.DirectionProjection),
              SkyGradientParams{ .Top = view.Lights.AmbientSky, .Bottom = view.Lights.AmbientGround });
    ++draws.DrawCalls;
}

void SkyRenderFeature::Teardown()
{
    Pass.Teardown();
}
