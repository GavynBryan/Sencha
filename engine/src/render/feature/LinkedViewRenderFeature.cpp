#include <render/feature/LinkedViewRenderFeature.h>

#include <core/logging/LoggingProvider.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/RenderFrameHealth.h>
#include <profiling/RenderStats.h>
#include <render/ViewScratchNeeds.h>

LinkedViewRenderFeature::LinkedViewRenderFeature(LinkedViewFrame& state, RenderViewRecords& views)
    : State(state)
    , Views(views)
{
    for (std::size_t slot = 0; slot < kMaxLinkedViews; ++slot)
    {
        SlotBodies[slot] = SlotBody{ .Feature = this, .Slot = slot };
        Bodies[slot] = FrameViewRecord{ [](void* self, const RenderFrame& frame, const FrameView&) {
                                           const SlotBody& body = *static_cast<const SlotBody*>(self);
                                           body.Feature->RecordView(frame, body.Slot);
                                       },
                                        &SlotBodies[slot] };
    }
}

bool LinkedViewRenderFeature::Setup(const RenderFeatureServices& services)
{
    Scratch = services.Scratch;
    Instrumentation = services.Instrumentation;
    Health = services.Backend->Health;
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<LinkedViewRenderFeature>() : nullptr;
    Recorder.Setup(*services.Backend);
    Composition.Setup(services.Logging);
    return true;
}

void LinkedViewRenderFeature::MeasureNeeds()
{
    const std::uint64_t uniformAlignment = Scratch->GetUniformAlignment();
    const std::span<const LinkedView> views = State.Views();
    for (std::size_t slot = 0; slot < views.size(); ++slot)
    {
        const RenderViewFrame& record = Views[views[slot].Record];
        Needs[slot] =
            ScratchNeedsOf(record, State.SurfaceCountIn(views[slot].Record, record), uniformAlignment);
    }
}

void LinkedViewRenderFeature::ShedAndCount()
{
    for (const LinkedView& view : State.Views())
    {
        if (view.Outcome != LinkedViewOutcome::Drawn)
            continue;
        RenderViewFrame& record = Views[view.Record];
        if (Plan.AdmissionOf(view) == LinkedViewAdmission::WithoutOptional)
        {
            Totals.ParticlesDropped +=
                static_cast<std::uint32_t>(record.Particles.Instances.size() + record.Particles.MeshInstances.size());
            record.Particles.Clear();
            if (Health != nullptr)
                Health->DecalsDropped += static_cast<std::uint32_t>(record.Queue.Decals().size());
            record.Queue.ClearDecals();
        }
        const RenderExtent extent = Plan.TargetOf(view).Extent;
        Totals.TargetPixels += static_cast<std::uint64_t>(extent.Width) * extent.Height;
        Totals.DrawnPixels += static_cast<std::uint64_t>(view.Scissor.Width) * view.Scissor.Height;
        Totals.TargetBytes += Recorder.TargetBytes(extent);
    }
}

void LinkedViewRenderFeature::OnDraw(const RenderFrame& frame)
{
    Recorder.BeginFrame(frame.FrameInFlightIndex);
    Composition.Clear();
    Totals = {};

    const std::span<LinkedView> views = State.Views();
    if (!views.empty() && Scratch != nullptr)
    {
        MeasureNeeds();
        const RenderViewFrame& main = Views.Main();
        const LinkedViewScratchNeeds mainNeeds = ScratchNeedsOf(
            main, State.SurfaceCountIn(kMainRenderView, main), Scratch->GetUniformAlignment());
        const LinkedViewTargetSource targets{
            .Acquire = [](void* self, std::size_t slot) {
                auto& feature = *static_cast<LinkedViewRenderFeature*>(self);
                return feature.Recorder.Acquire(slot, feature.State.TargetExtent());
            },
            .Self = this,
        };
        Plan.Decide(views, Scratch->Room(), mainNeeds,
                    std::span<const LinkedViewScratchNeeds>(Needs).first(views.size()), targets);
        ShedAndCount();
        Plan.Declare(views, Views, Bodies, Composition);
    }
    for (std::size_t slot = 0; slot < kMaxLinkedViews; ++slot)
        if (slot >= views.size() || views[slot].Outcome != LinkedViewOutcome::Drawn)
            Recorder.NoteQuiet(slot);

    if (Totals.TargetPixels > 0)
    {
        BeginGpuScope(frame, GpuScope::LinkedViews);
        Composition.Execute(frame);
        EndGpuScope(frame, GpuScope::LinkedViews);
    }
    Publish(State.FinishRecording());
}

void LinkedViewRenderFeature::RecordView(const RenderFrame& frame, std::size_t slot)
{
    const LinkedView& view = State.Views()[slot];
    Recording = &frame;
    DrawingRecord = view.Record;
    Recorder.Record(*frame.Backend, slot, view.Scissor, [this](const FrameContext& context) { DrawContent(context); });
    Recording = nullptr;
    DrawingRecord = kMainRenderView;
}

void LinkedViewRenderFeature::DrawContent(const FrameContext& context)
{
    RenderFrame inner = *Recording;
    inner.Backend = &context;
    for (ISceneViewContent* content : Content)
        content->RecordView(inner, DrawingRecord, Views[DrawingRecord], Totals.Draws);
}

void LinkedViewRenderFeature::Publish(const LinkedViewDropReport& report)
{
    if (Log != nullptr)
    {
        if (report.Started)
            Log->Warn("Linked views dropped to the flat surface: {} this frame ({} past render.linked_views.max, {} "
                      "without a target, {} without frame scratch, {} inside a view not drawn); counting "
                      "until none are",
                      report.Dropped, report.OverCap, report.NoTarget, report.NoScratch, report.ParentNotDrawn);
        if (report.Ended.has_value())
            Log->Info("Linked views are all drawn again after {} frames that dropped {} in all",
                      report.Ended->Periods, report.Ended->Failures);
    }
    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    RenderStats& stats = *Instrumentation->Stats;
    stats.LinkedViewsRequested = State.RequestCount();
    stats.LinkedViewsDrawn = State.DrawnCount();
    stats.LinkedViewsDropped = report.Dropped;
    stats.LinkedViewsDepthLimited = State.RequestCounts().DepthLimited;
    stats.LinkedViewsBelowArea = State.RequestCounts().BelowArea;
    stats.LinkedViewTargetPixels = Totals.TargetPixels;
    stats.LinkedViewDrawnPixels = Totals.DrawnPixels;
    stats.LinkedViewTargetBytes = Totals.TargetBytes;
    stats.LinkedViewQueueItems = Totals.Draws.QueueItems;
    stats.LinkedViewDrawCalls = Totals.Draws.DrawCalls;
    stats.LinkedViewFallbackDraws = Totals.Draws.FlatSurfaces;
    stats.LinkedViewTargetsResident = static_cast<std::uint32_t>(Recorder.ResidentTargets());
    stats.ParticlesDroppedFromLinkedViews += Totals.ParticlesDropped;
}

void LinkedViewRenderFeature::Teardown()
{
    Recorder.Teardown();
}
