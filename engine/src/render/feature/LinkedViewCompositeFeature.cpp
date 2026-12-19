#include <render/feature/LinkedViewCompositeFeature.h>

#include <core/logging/LoggingProvider.h>
#include <profiling/RenderStats.h>

LinkedViewCompositeFeature::LinkedViewCompositeFeature(const LinkedViewFrame& state, const RenderViewFrame& main)
    : State(state)
    , Main(main)
{
}

bool LinkedViewCompositeFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<LinkedViewCompositeFeature>() : nullptr;
    Pass.Setup(*services.Backend);
    return true;
}

void LinkedViewCompositeFeature::OnDraw(const RenderFrame& frame)
{
    const bool hasSurfaces = !State.Views().empty() || !Main.FlatApertures.empty();
    SceneViewDraws draws;
    if (hasSurfaces)
        RecordView(frame, kMainRenderView, Main, draws);
    ReportMissingSurfaces();
    if (!hasSurfaces || Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    Instrumentation->Stats->LinkedViewCompositeDraws = State.DrawnCount();
    Instrumentation->Stats->LinkedViewFallbackDraws += draws.FlatSurfaces;
}

void LinkedViewCompositeFeature::ReportMissingSurfaces()
{
    const RepeatedFailureLog::Report report = MissingRuns.EndPeriod(MissingSurfaces);
    if (Log != nullptr && report.Started)
        Log->Warn("Linked view surfaces not drawn: {} this frame, for want of frame scratch or a pipeline; the walls "
                  "they lie over are cut away, so each leaves a hole; counting until none are",
                  MissingSurfaces);
    if (Log != nullptr && report.Ended.has_value())
        Log->Info("Linked view surfaces are all drawn again after {} frames that missed {} in all",
                  report.Ended->Periods, report.Ended->Failures);
    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
        Instrumentation->Stats->LinkedSurfacesMissing = MissingSurfaces;
    MissingSurfaces = 0;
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
        Pass.Draw(*frame.Backend, view.Camera, nearPlane, Surfaces);
    draws.DrawCalls += drawn.DrawCalls;
    MissingSurfaces += static_cast<std::uint32_t>(Surfaces.size()) - drawn.Drawn;
    draws.FlatSurfaces += drawn.Drawn > withTarget ? drawn.Drawn - withTarget : 0u;
}

void LinkedViewCompositeFeature::Teardown()
{
    Pass.Teardown();
}
