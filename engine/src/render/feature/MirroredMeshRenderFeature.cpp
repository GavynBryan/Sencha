#include <render/feature/MirroredMeshRenderFeature.h>

#include <profiling/CpuScopeTimings.h>

MirroredMeshRenderFeature::MirroredMeshRenderFeature(const RenderViewFrame& view, MeshRenderFeature& meshes)
    : View(view)
    , Meshes(meshes)
{
}

bool MirroredMeshRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    return true;
}

void MirroredMeshRenderFeature::OnDraw(const RenderFrame& frame)
{
    CpuScopeTimer timer(Instrumentation != nullptr ? Instrumentation->CpuScopes : nullptr, CpuScope::ForwardRecord);
    CountMeshDraws(Instrumentation, Meshes.DrawMirrored(frame, View));
}
