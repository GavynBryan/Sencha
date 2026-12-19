#include <render/feature/MeshRenderFeature.h>

#include <profiling/CpuScopeTimings.h>
#include <profiling/RenderInstrumentation.h>
#include <profiling/RenderStats.h>

void CountMeshDraws(const RenderInstrumentation* instrumentation, const MeshForwardPass::DrawStats& drawn)
{
    if (instrumentation == nullptr || instrumentation->Stats == nullptr)
        return;
    RenderStats& out = *instrumentation->Stats;
    out.VisibleObjects += drawn.QueueItems;
    out.DrawCalls += drawn.DrawCalls;
    out.SubmittedTriangles += drawn.Triangles;
    out.PipelineSwitches += drawn.PipelineSwitches;
    out.MaterialSwitches += drawn.MaterialSwitches;
    out.InstancesDropped += drawn.InstancesDropped;
    out.PassesSkipped += drawn.Skipped ? 1u : 0u;
}

MeshRenderFeature::MeshRenderFeature(const RenderViewFrame& view,
                                     StaticMeshCache& meshes,
                                     MaterialCache& materials,
                                     std::shared_ptr<LightBindings> bindings,
                                     const SkinnedMeshCache* skinnedMeshes,
                                     std::shared_ptr<const SkinnedPoseFrameData> skinnedPoses,
                                     ProbeVolumeSet* probes,
                                     const FluidRippleMap* ripples)
    : View(view)
    , Meshes(&meshes)
    , SkinnedMeshes(skinnedMeshes)
    , Materials(&materials)
    , Bindings(std::move(bindings))
    , SkinnedPoses(std::move(skinnedPoses))
    , Probes(probes)
    , Ripples(ripples)
{
}

bool MeshRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    Pass.Setup(*services.Backend, *Bindings);
    Pass.SetSkinnedPoses(SkinnedPoses.get());
    Pass.SetFluidRipples(Ripples);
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
        CountMeshDraws(Instrumentation, Pass.DrawOpaque(*frame.Backend, ContextOf(View)));
    }
    EndGpuScope(frame, GpuScope::ForwardOpaque);
}

MeshForwardPass::DrawContext MeshRenderFeature::ContextOf(const RenderViewFrame& view)
{
    return { .Camera = view.Camera,
             .Lights = view.Lights,
             .Queue = view.Queue,
             .Meshes = *Meshes,
             .Materials = *Materials,
             .SkinnedMeshes = SkinnedMeshes };
}

void MeshRenderFeature::RecordView(const RenderFrame& frame, std::size_t, const RenderViewFrame& view,
                                   SceneViewDraws& draws)
{
    const MeshForwardPass::DrawStats drawn = Pass.DrawOpaque(*frame.Backend, ContextOf(view));
    draws.QueueItems += drawn.QueueItems;
    draws.DrawCalls += drawn.DrawCalls;
}

MeshForwardPass::DrawStats MeshRenderFeature::DrawBlended(const RenderFrame& frame, const RenderViewFrame& view)
{
    return Pass.DrawBlended(*frame.Backend, ContextOf(view));
}

bool MeshRenderFeature::BlendedSamplesSceneDepth(const RenderViewFrame& view) const
{
    return MeshForwardPass::BlendedSamplesSceneDepth(view.Queue, *Materials, view.Lights);
}

void MeshRenderFeature::Teardown()
{
    Pass.Teardown();
}
