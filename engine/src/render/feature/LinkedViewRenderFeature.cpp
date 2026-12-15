#include <render/feature/LinkedViewRenderFeature.h>

#include <core/logging/LoggingProvider.h>
#include <graphics/GpuFrameScratch.h>
#include <profiling/RenderStats.h>
#include <render/pass/MeshForwardPass.h>

#include <string_view>

namespace
{
[[nodiscard]] std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment)
{
    return alignment == 0 ? value : (value + alignment - 1) / alignment * alignment;
}

[[nodiscard]] std::size_t PoolIndex(ScratchTag tag)
{
    return static_cast<std::size_t>(PoolOf(tag));
}
} // namespace

LinkedViewScratchNeeds ScratchNeedsOf(const RenderViewFrame& view, std::size_t surfaces, std::uint64_t uniformAlignment)
{
    constexpr std::uint64_t vertex = GpuFrameScratch::kVertexAlignment;
    LinkedViewScratchNeeds needs;
    // The uniform block starts on its own alignment, after streams that end on a vertex alignment.
    const std::uint64_t padding = uniformAlignment > vertex ? uniformAlignment - vertex : 0;
    needs.Essential[PoolIndex(ScratchTag::ForwardViewUniforms)] =
        AlignUp(sizeof(MeshViewUniforms), uniformAlignment) + padding;
    needs.Essential[PoolIndex(ScratchTag::ForwardInstanceData)] =
        AlignUp((view.Queue.Opaque().size() + view.Queue.Transparent().size()) * sizeof(MeshInstanceData), vertex);
    const std::size_t particles = view.Particles.Instances.empty() ? 0 : view.Particles.Instances.size() + 1;
    needs.Optional[PoolIndex(ScratchTag::ParticleInstances)] =
        AlignUp(particles * sizeof(ParticleRenderInstance), vertex)
        + AlignUp(view.Particles.MeshInstances.size() * sizeof(ParticleMeshInstance), vertex)
        + AlignUp(surfaces * sizeof(LinkedViewSurfaceInstance), vertex);
    return needs;
}

LinkedViewRenderFeature::LinkedViewRenderFeature(LinkedViewFrame& state, std::span<RenderViewFrame> views)
    : State(state)
    , Views(views)
{
}

bool LinkedViewRenderFeature::Setup(const RenderFeatureServices& services)
{
    Scratch = services.Scratch;
    Instrumentation = services.Instrumentation;
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<LinkedViewRenderFeature>() : nullptr;
    Recorder.Setup(*services.Backend);
    Composition.Setup(services.Logging);
    return true;
}

void LinkedViewRenderFeature::Admit()
{
    const std::span<LinkedView> views = State.Views();
    const std::uint64_t uniformAlignment = Scratch->GetUniformAlignment();
    const RenderViewFrame& main = Views[kMainRenderView];
    const LinkedViewScratchNeeds mainNeeds =
        ScratchNeedsOf(main, State.SurfaceCountIn(kMainRenderView, main), uniformAlignment);
    for (std::size_t slot = 0; slot < views.size(); ++slot)
    {
        const RenderViewFrame& record = Views[views[slot].Record];
        Needs[slot] = ScratchNeedsOf(record, State.SurfaceCountIn(views[slot].Record, record), uniformAlignment);
        ParentSlots[slot] = State.ParentSlotOf(slot);
    }
    AdmitLinkedViews(Scratch->Room(), CombinedNeed(mainNeeds.Essential, mainNeeds.Optional),
                     std::span<const LinkedViewScratchNeeds>(Needs).first(views.size()),
                     std::span<const std::size_t>(ParentSlots).first(views.size()),
                     std::span<LinkedViewAdmission>(Admissions).first(views.size()));
}

void LinkedViewRenderFeature::Decide(std::size_t slot)
{
    LinkedView& view = State.Views()[slot];
    RenderViewFrame& record = Views[view.Record];
    const std::size_t parent = ParentSlots[slot];
    if (parent != kNoLinkedViewSlot
        && (State.Views()[parent].Outcome != LinkedViewOutcome::Drawn
            || Admissions[parent] != LinkedViewAdmission::Whole))
    {
        view.Outcome = LinkedViewOutcome::ParentNotDrawn;
        return;
    }
    if (Admissions[slot] == LinkedViewAdmission::Dropped)
    {
        view.Outcome = LinkedViewOutcome::NoScratch;
        return;
    }
    const std::optional<LinkedViewTarget> target = Recorder.Acquire(slot, State.TargetExtent());
    if (!target)
    {
        view.Outcome = LinkedViewOutcome::NoTarget;
        return;
    }
    if (Admissions[slot] == LinkedViewAdmission::WithoutOptional)
    {
        Totals.ParticlesDropped +=
            static_cast<std::uint32_t>(record.Particles.Instances.size() + record.Particles.MeshInstances.size());
        record.Particles.Clear();
        record.FlatApertures.clear();
    }
    view.Outcome = LinkedViewOutcome::Drawn;
    view.TargetBindless = target->Bindless;
    Targets[slot] = *target;
    Totals.TargetPixels += static_cast<std::uint64_t>(target->Extent.Width) * target->Extent.Height;
    Totals.DrawnPixels += static_cast<std::uint64_t>(view.Scissor.Width) * view.Scissor.Height;
    Totals.TargetBytes += Recorder.TargetBytes(target->Extent);
}

void LinkedViewRenderFeature::Declare(std::size_t slot)
{
    static constexpr std::array<std::string_view, kMaxLinkedViews> kRecordedNames{
        "linked_view_0", "linked_view_1", "linked_view_2", "linked_view_3",
        "linked_view_4", "linked_view_5", "linked_view_6", "linked_view_7",
    };
    static_assert(!kRecordedNames.back().empty(), "a point name for every view slot");
    const std::span<LinkedView> views = State.Views();
    LinkedView& view = views[slot];
    std::array<DependencyPointId, kMaxLinkedViews> seenInIt{};
    std::size_t seen = 0;
    for (std::size_t child = slot + 1; child < views.size(); ++child)
        if (ParentSlots[child] == slot && views[child].Outcome == LinkedViewOutcome::Drawn)
            seenInIt[seen++] = Recorded[child];
    Recorded[slot] = Composition.DeclarePoint(kRecordedNames[slot]);
    Composition.AddView({
        .View = { .Name = "linked_view", .Target = Targets[slot].Id, .Camera = Views[view.Record].Camera, .User = &view },
        .Record = { [](void* self, const RenderFrame& context, const FrameView& declared)
                    { static_cast<LinkedViewRenderFeature*>(self)->RecordView(context, declared); },
                    this },
        .Produces = Recorded[slot],
        .DependsOn = std::span<const DependencyPointId>(seenInIt).first(seen),
    });
}

void LinkedViewRenderFeature::OnDraw(const RenderFrame& frame)
{
    Recorder.BeginFrame(frame.FrameInFlightIndex);
    Composition.Clear();
    Totals = {};

    const std::span<LinkedView> views = State.Views();
    if (!views.empty() && Scratch != nullptr)
    {
        Admit();
        // In the order chosen, so a view's parent has its outcome first; declared in
        // reverse, so the views seen in a view record before it samples them.
        for (std::size_t slot = 0; slot < views.size(); ++slot)
            Decide(slot);
        for (std::size_t slot = views.size(); slot-- > 0;)
            if (views[slot].Outcome == LinkedViewOutcome::Drawn)
                Declare(slot);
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

void LinkedViewRenderFeature::RecordView(const RenderFrame& frame, const FrameView& declared)
{
    const LinkedView& view = *static_cast<const LinkedView*>(declared.User);
    const std::size_t slot = static_cast<std::size_t>(&view - State.Views().data());
    Recording = &frame;
    Drawing = &Views[view.Record];
    Recorder.Record(*frame.Backend, slot, view.Scissor, [this](const FrameContext& context) { DrawContent(context); });
    Recording = nullptr;
    Drawing = nullptr;
}

void LinkedViewRenderFeature::DrawContent(const FrameContext& context)
{
    RenderFrame inner = *Recording;
    inner.Backend = &context;
    for (ISceneViewContent* content : Content)
        content->RecordView(inner, *Drawing, Totals.Draws);
}

void LinkedViewRenderFeature::Publish(const LinkedViewDropReport& report)
{
    if (Log != nullptr)
    {
        if (report.Started)
            Log->Warn("Linked views dropped to the flat surface: {} this frame ({} past render.linked_views.max, {} "
                      "without a target, {} without frame scratch, {} inside a view not drawn whole); counting "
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
