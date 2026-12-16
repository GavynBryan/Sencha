#include <render/feature/LinkedViewCompositeFeature.h>

#include <profiling/RenderStats.h>

LinkedViewCompositeFeature::LinkedViewCompositeFeature(const LinkedViewFrame& state, const RenderViewFrame& main)
    : State(state)
    , Main(main)
{
}

bool LinkedViewCompositeFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    Pass.Setup(*services.Backend);
    return true;
}

void LinkedViewCompositeFeature::OnDraw(const RenderFrame& frame)
{
    if (State.Views().empty() && Main.FlatApertures.empty())
        return;
    SceneViewDraws draws;
    RecordView(frame, kMainRenderView, Main, draws);
    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    Instrumentation->Stats->LinkedViewCompositeDraws = State.DrawnCount();
    Instrumentation->Stats->LinkedViewFallbackDraws += draws.FlatSurfaces;
}

void LinkedViewCompositeFeature::RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                                            SceneViewDraws& draws)
{
    Surfaces.clear();
    const std::uint32_t withTarget = State.AppendSurfacesIn(record, view, Surfaces);
    if (Surfaces.empty())
        return;
    const LinkedViewSurfaceNearPlane nearPlane =
        view.ClampsSurfaceDepth ? LinkedViewSurfaceNearPlane::Clamp : LinkedViewSurfaceNearPlane::Clip;
    const LinkedViewSurfaceDrawResult drawn =
        Pass.Draw(*frame.Backend, view.Camera.ViewProjection, nearPlane, Surfaces);
    draws.DrawCalls += drawn.DrawCalls;
    draws.FlatSurfaces += drawn.Drawn > withTarget ? drawn.Drawn - withTarget : 0u;
}

void LinkedViewCompositeFeature::Teardown()
{
    Pass.Teardown();
}
