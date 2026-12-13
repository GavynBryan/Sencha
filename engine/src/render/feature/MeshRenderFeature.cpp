#include <render/feature/MeshRenderFeature.h>

#include <profiling/CpuScopeTimings.h>
#include <profiling/RenderInstrumentation.h>
#include <profiling/RenderStats.h>


MeshRenderFeature::MeshRenderFeature(const RenderViewFrame& view,
                                     StaticMeshCache& meshes,
                                     MaterialCache& materials,
                                     std::shared_ptr<LightBindings> bindings,
                                     const SkinnedMeshCache* skinnedMeshes,
                                     std::shared_ptr<const SkinnedPoseFrameData> skinnedPoses,
                                     ProbeVolumeSet* probes)
    : View(view)
    , Meshes(&meshes)
    , SkinnedMeshes(skinnedMeshes)
    , Materials(&materials)
    , Bindings(std::move(bindings))
    , SkinnedPoses(std::move(skinnedPoses))
    , Probes(probes)
{
}

bool MeshRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    Pass.Setup(*services.Backend, *Bindings);
    Pass.SetSkinnedPoses(SkinnedPoses.get());
    // The pass degrades to inert when the lighting bindings are unusable,
    // which is a deliberate policy: the frame still presents. That is not a
    // setup failure.
    return true;
}

void MeshRenderFeature::OnDraw(const RenderFrame& frame)
{
    // Ahead of the early-out: a frame that draws nothing still retires the
    // probe slots whose zones unloaded, and a stalled reclaim would deny the
    // zone streaming in behind them.
    if (Probes != nullptr)
        Probes->BeginFrame(frame.Retirement);

    BeginGpuScope(frame, GpuScope::ForwardOpaque);
    {
        CpuScopeTimer timer(
            Instrumentation != nullptr ? Instrumentation->CpuScopes : nullptr,
            CpuScope::ForwardRecord);
        Draw(frame, View, false);
    }
    EndGpuScope(frame, GpuScope::ForwardOpaque);

    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
    {
        const MeshForwardPass::DrawStats stats = Pass.GetLastDrawStats();
        RenderStats& out = *Instrumentation->Stats;
        out.VisibleObjects = stats.QueueItems;
        out.DrawCalls = stats.DrawCalls;
        out.SubmittedTriangles = stats.Triangles;
        out.PipelineSwitches = stats.PipelineSwitches;
        out.MaterialSwitches = stats.MaterialSwitches;
        out.InstancesDropped = stats.InstancesDropped;
        if (stats.Skipped)
            ++out.PassesSkipped;
    }
}

void MeshRenderFeature::Draw(const RenderFrame& frame, const RenderViewFrame& view, bool throughLink)
{
    Pass.Draw(*frame.Backend, MeshForwardPass::DrawContext{ .Camera = view.Camera,
                                                            .Lights = view.Lights,
                                                            .Queue = view.Queue,
                                                            .Meshes = *Meshes,
                                                            .Materials = *Materials,
                                                            .SkinnedMeshes = SkinnedMeshes,
                                                            .PrewarmClipped = throughLink });
}

void MeshRenderFeature::RecordView(const RenderFrame& frame, const RenderViewFrame& view, SceneViewDraws& draws)
{
    Draw(frame, view, true);
    const MeshForwardPass::DrawStats stats = Pass.GetLastDrawStats();
    draws.QueueItems += stats.QueueItems;
    draws.DrawCalls += stats.DrawCalls;
}

void MeshRenderFeature::Teardown()
{
    Pass.Teardown();
}
