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
    RecordView(frame, Main, draws);
    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    Instrumentation->Stats->LinkedViewCompositeDraws = State.DrawnCount();
    Instrumentation->Stats->LinkedViewFallbackDraws += draws.FlatSurfaces;
}

void LinkedViewCompositeFeature::RecordView(const RenderFrame& frame, const RenderViewFrame& view,
                                            SceneViewDraws& draws)
{
    Surfaces.clear();
    std::uint32_t withTarget = 0;
    if (view.ShowsLinkedViews)
        for (const LinkedView& linked : State.Views())
        {
            const bool drawn = linked.Outcome == LinkedViewOutcome::Drawn;
            Surfaces.push_back(MakeLinkedViewSurface(linked.Near, view.Camera, State.Look,
                                                     drawn ? linked.TargetBindless : kNoLinkedViewTarget));
            withTarget += drawn ? 1u : 0u;
        }
    for (const ApertureFrame& flat : view.FlatApertures)
        Surfaces.push_back(MakeLinkedViewSurface(flat, view.Camera, State.Look));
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
