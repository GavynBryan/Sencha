#include <render/feature/LinkedViewCompositeFeature.h>

#include <profiling/RenderStats.h>

LinkedViewCompositeFeature::LinkedViewCompositeFeature(const LinkedViewFrame& state, const CameraRenderData& camera)
    : State(state)
    , Camera(camera)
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
    if (State.Views().empty() && State.MainFlat().empty())
        return;

    Surfaces.clear();
    std::uint32_t composited = 0;
    for (const LinkedView& view : State.Views())
    {
        const bool drawn = view.Outcome == LinkedViewOutcome::Drawn;
        Surfaces.push_back(MakeLinkedViewSurface(view.Near, State.Look, drawn ? view.TargetBindless : kNoLinkedViewTarget));
        composited += drawn ? 1u : 0u;
    }
    for (const ApertureFrame& flat : State.MainFlat())
        Surfaces.push_back(MakeLinkedViewSurface(flat, State.Look));

    const LinkedViewSurfaceDrawResult drawn = Pass.Draw(*frame.Backend, Camera.ViewProjection, Surfaces);
    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr || drawn.Drawn == 0)
        return;
    Instrumentation->Stats->LinkedViewCompositeDraws = composited;
    Instrumentation->Stats->LinkedViewFallbackDraws += drawn.Drawn - composited;
}

void LinkedViewCompositeFeature::Teardown()
{
    Pass.Teardown();
}
