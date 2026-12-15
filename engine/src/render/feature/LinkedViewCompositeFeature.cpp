#include <render/feature/LinkedViewCompositeFeature.h>

#include <profiling/RenderStats.h>

LinkedViewCompositeFeature::LinkedViewCompositeFeature(const LinkedViewFrame& state,
                                                       std::span<const RenderViewFrame> views)
    : State(state)
    , Views(views)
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
    const RenderViewFrame& main = Views[kMainRenderView];
    if (State.Views().empty() && main.FlatApertures.empty())
        return;
    SceneViewDraws draws;
    RecordView(frame, main, draws);
    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    Instrumentation->Stats->LinkedViewCompositeDraws = State.DrawnCount();
    Instrumentation->Stats->LinkedViewFallbackDraws += draws.FlatSurfaces;
}

void LinkedViewCompositeFeature::RecordView(const RenderFrame& frame, const RenderViewFrame& view,
                                            SceneViewDraws& draws)
{
    Surfaces.clear();
    const auto record = static_cast<std::size_t>(&view - Views.data());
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
