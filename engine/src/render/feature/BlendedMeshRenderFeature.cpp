#include <render/feature/BlendedMeshRenderFeature.h>

#include <profiling/CpuScopeTimings.h>

BlendedMeshRenderFeature::BlendedMeshRenderFeature(const RenderViewFrame& view, MeshRenderFeature& meshes)
    : View(view)
    , Meshes(meshes)
{
}

bool BlendedMeshRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    return true;
}

bool BlendedMeshRenderFeature::SamplesSceneDepth() const
{
    return Meshes.BlendedSamplesSceneDepth(View);
}

void BlendedMeshRenderFeature::OnDraw(const RenderFrame& frame)
{
    CpuScopeTimer timer(Instrumentation != nullptr ? Instrumentation->CpuScopes : nullptr, CpuScope::ForwardRecord);
    CountMeshDraws(Instrumentation, Meshes.DrawBlended(frame, View));
}

void BlendedMeshRenderFeature::RecordView(const RenderFrame& frame, std::size_t, const RenderViewFrame& view,
                                          SceneViewDraws& draws)
{
    const MeshForwardPass::DrawStats drawn = Meshes.DrawBlended(frame, view);
    draws.QueueItems += drawn.QueueItems;
    draws.DrawCalls += drawn.DrawCalls;
}
