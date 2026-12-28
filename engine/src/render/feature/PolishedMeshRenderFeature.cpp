#include <render/feature/PolishedMeshRenderFeature.h>

#include <profiling/CpuScopeTimings.h>
#include <profiling/RenderInstrumentation.h>

PolishedMeshRenderFeature::PolishedMeshRenderFeature(const RenderViewFrame& view, MeshRenderFeature& meshes)
    : View(view)
    , Meshes(meshes)
{
}

bool PolishedMeshRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    return true;
}

SceneReads PolishedMeshRenderFeature::ReadsOfScene() const
{
    const bool allowed = View.PolishedMirrorsSceneOnScreen && View.ScreenCanBeSearched();
    return allowed ? Meshes.PolishedReadsOfScene(View) : SceneReads{};
}

void PolishedMeshRenderFeature::OnDraw(const RenderFrame& frame)
{
    if (!ReadsOfScene().Any())
        return;
    BeginGpuScope(frame, GpuScope::ForwardPolished);
    {
        CpuScopeTimer timer(Instrumentation != nullptr ? Instrumentation->CpuScopes : nullptr, CpuScope::ForwardRecord);
        CountMeshDraws(Instrumentation, Meshes.DrawPolished(frame, View));
    }
    EndGpuScope(frame, GpuScope::ForwardPolished);
}
