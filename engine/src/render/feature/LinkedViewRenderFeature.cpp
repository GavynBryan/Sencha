#include <render/feature/LinkedViewRenderFeature.h>

#include <core/logging/LoggingProvider.h>
#include <graphics/GpuFrameScratch.h>
#include <profiling/RenderStats.h>
#include <render/CameraProjection.h>
#include <render/pass/MeshForwardPass.h>

namespace
{
[[nodiscard]] std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment)
{
    return alignment == 0 ? value : (value + alignment - 1) / alignment * alignment;
}

[[nodiscard]] LinkedViewScratchNeed ForwardScratchNeed(const RenderQueue& queue, std::uint64_t uniformAlignment)
{
    return LinkedViewScratchNeed{
        .ViewUniformBytes = AlignUp(sizeof(MeshViewUniforms), uniformAlignment),
        .InstanceBytes = AlignUp((queue.Opaque().size() + queue.Transparent().size()) * sizeof(MeshInstanceData),
                                 GpuFrameScratch::kVertexAlignment),
    };
}

[[nodiscard]] LinkedViewScratchNeed operator+(const LinkedViewScratchNeed& a, const LinkedViewScratchNeed& b)
{
    return { a.ViewUniformBytes + b.ViewUniformBytes, a.InstanceBytes + b.InstanceBytes };
}
} // namespace

LinkedViewRenderFeature::LinkedViewRenderFeature(LinkedViewFrame& state, std::span<RenderViewFrame> views,
                                                 MeshRenderFeature& mesh, StaticMeshCache& meshes,
                                                 MaterialCache& materials, const SkinnedMeshCache* skinnedMeshes)
    : State(state)
    , Views(views)
    , Mesh(mesh)
    , Meshes(meshes)
    , Materials(materials)
    , SkinnedMeshes(skinnedMeshes)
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

void LinkedViewRenderFeature::OnDraw(const RenderFrame& frame)
{
    Recorder.BeginFrame(frame.FrameInFlightIndex);
    Composition.Clear();
    Totals = {};

    std::span<LinkedView> views = State.Views();
    std::array<bool, kMaxLinkedViews> drawing{};
    if (!views.empty() && Scratch != nullptr)
    {
        const std::uint64_t uniformAlignment = Scratch->GetUniformAlignment();
        LinkedViewScratchNeed reserved = ForwardScratchNeed(Views[kMainRenderView].Queue, uniformAlignment);
        for (std::size_t slot = 0; slot < views.size(); ++slot)
        {
            LinkedView& view = views[slot];
            const RenderViewFrame& record = Views[view.Record];
            const LinkedViewScratchNeed need = ForwardScratchNeed(record.Queue, uniformAlignment);
            if (!AdmitLinkedViewScratch(Scratch->AvailableBytes(ScratchTag::ForwardViewUniforms, uniformAlignment),
                                        Scratch->AvailableBytes(ScratchTag::ForwardInstanceData,
                                                                GpuFrameScratch::kVertexAlignment),
                                        need, reserved))
            {
                view.Outcome = LinkedViewOutcome::NoScratch;
                continue;
            }
            const std::optional<LinkedViewTarget> target = Recorder.Acquire(slot, State.TargetExtent());
            if (!target)
            {
                view.Outcome = LinkedViewOutcome::NoTarget;
                continue;
            }
            reserved = reserved + need;
            view.Outcome = LinkedViewOutcome::Drawn;
            view.TargetBindless = target->Bindless;
            drawing[slot] = true;
            Totals.TargetPixels += static_cast<std::uint64_t>(target->Extent.Width) * target->Extent.Height;
            Totals.TargetBytes += Recorder.TargetBytes(target->Extent);
            Composition.AddView({
                .View = { .Name = "linked_view", .Target = target->Id, .Camera = record.Camera, .User = &view },
                .Record = { [](void* self, const RenderFrame& context, const FrameView& declared)
                            { static_cast<LinkedViewRenderFeature*>(self)->RecordView(context, declared); },
                            this },
            });
        }
    }
    for (std::size_t slot = 0; slot < drawing.size(); ++slot)
        if (!drawing[slot])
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
    LinkedView& view = *static_cast<LinkedView*>(declared.User);
    const std::size_t slot = static_cast<std::size_t>(&view - State.Views().data());
    const RenderViewFrame& record = Views[view.Record];
    const RenderViewFrame& main = Views[kMainRenderView];

    Surfaces.clear();
    for (const ApertureFrame& flat : State.FlatIn(slot))
        Surfaces.push_back(MakeLinkedViewSurface(flat, State.Look));

    const RenderLightSet& lights = record.Lights;
    const LinkedViewDrawInputs inputs{
        .Scissor = view.Scissor,
        .SkyEnabled = lights.SkyEnabled,
        // The carried camera's projection differs from the main one in its depth
        // row alone; the sky reads directions, so it takes the untilted one.
        .InverseSkyViewProjection = MakeInverseSkyViewProjection(record.Camera.View, main.Camera.Projection),
        .Sky = SkyGradientParams{ .Top = lights.AmbientSky, .Bottom = lights.AmbientGround },
        .ViewProjection = record.Camera.ViewProjection,
        .Particles = &record.Particles,
        .ParticleMeshPush = ParticleMeshPushConstants{
            .ViewProjection = record.Camera.ViewProjection,
            .AmbientSky = Vec4(lights.AmbientSky.X, lights.AmbientSky.Y, lights.AmbientSky.Z, 0.0f),
            .AmbientGround = Vec4(lights.AmbientGround.X, lights.AmbientGround.Y, lights.AmbientGround.Z,
                                  lights.MinAmbient),
        },
        .Surfaces = Surfaces,
    };

    Drawing = &record;
    LinkedViewRecordResult result;
    Recorder.Record(*frame.Backend, slot, inputs,
                    [this](const FrameContext& context) { DrawViewMeshes(context); }, result);
    Drawing = nullptr;
    Totals.DrawCalls += result.Particles.DrawCalls + result.ParticleMeshes.DrawCalls + result.Surfaces.DrawCalls;
    Totals.FlatSurfaces += result.Surfaces.Drawn;
}

void LinkedViewRenderFeature::DrawViewMeshes(const FrameContext& context)
{
    MeshForwardPass& pass = Mesh.ForwardPass();
    pass.Draw(context, MeshForwardPass::DrawContext{ .Camera = Drawing->Camera,
                                                     .Lights = Drawing->Lights,
                                                     .Queue = Drawing->Queue,
                                                     .Meshes = Meshes,
                                                     .Materials = Materials,
                                                     .SkinnedMeshes = SkinnedMeshes });
    const MeshForwardPass::DrawStats stats = pass.GetLastDrawStats();
    Totals.QueueItems += stats.QueueItems;
    Totals.DrawCalls += stats.DrawCalls;
}

void LinkedViewRenderFeature::Publish(const LinkedViewDropReport& report)
{
    if (Log != nullptr)
    {
        if (report.Started)
            Log->Warn("Linked views dropped to the flat surface: {} this frame (render.linked_views.max, the "
                      "target or the frame scratch); counting until none are",
                      report.Dropped);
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
    stats.LinkedViewTargetPixels = Totals.TargetPixels;
    stats.LinkedViewTargetBytes = Totals.TargetBytes;
    stats.LinkedViewQueueItems = Totals.QueueItems;
    stats.LinkedViewDrawCalls = Totals.DrawCalls;
    stats.LinkedViewFallbackDraws = Totals.FlatSurfaces;
    stats.LinkedViewTargetsResident = static_cast<std::uint32_t>(Recorder.ResidentTargets());
}

void LinkedViewRenderFeature::Teardown()
{
    Recorder.Teardown();
}
