#include <render/feature/BlendedMeshRenderFeature.h>

#include <profiling/CpuScopeTimings.h>
#include <render/CameraProjection.h>

SceneReads AllowedSceneReads(SceneReads wanted, const RenderViewFrame& view)
{
    const bool color = wanted.Color && view.CopiesSceneColor;
    return { .Depth = wanted.Depth,
             .Color = color,
             .Mirrored = wanted.Mirrored && color && view.MirrorsSceneOnScreen
                      && HasPerspective(view.Camera.Projection) };
}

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

SceneReads BlendedMeshRenderFeature::ReadsOfScene() const
{
    return AllowedSceneReads(Meshes.BlendedReadsOfScene(View), View);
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
