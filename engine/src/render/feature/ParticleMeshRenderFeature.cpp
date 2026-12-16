#include <render/feature/ParticleMeshRenderFeature.h>

#include <profiling/RenderStats.h>

ParticleMeshRenderFeature::ParticleMeshRenderFeature(const RenderViewFrame& view)
    : View(view)
{
}

bool ParticleMeshRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    Pass.Setup(*services.Backend);
    return true;
}

bool ParticleMeshRenderFeature::HasWork(const RenderViewFrame& view)
{
    const ParticleRenderFrame& particles = view.Particles;
    return !particles.MeshInstances.empty() || particles.MeshParticlesOverBudget > 0
        || particles.MeshParticlesUnresolved > 0;
}

ParticleMeshDrawResult ParticleMeshRenderFeature::Draw(const RenderFrame& frame, const RenderViewFrame& view)
{
    const RenderLightSet& lights = view.Lights;
    const ParticleMeshPushConstants push{
        .ViewProjection = view.Camera.ViewProjection,
        .AmbientSky = Vec4(lights.AmbientSky.X, lights.AmbientSky.Y, lights.AmbientSky.Z, 0.0f),
        .AmbientGround = Vec4(lights.AmbientGround.X, lights.AmbientGround.Y, lights.AmbientGround.Z,
                              lights.MinAmbient),
    };
    return Pass.Draw(*frame.Backend, push, view.Particles);
}

void ParticleMeshRenderFeature::OnDraw(const RenderFrame& frame)
{
    if (!HasWork(View))
        return;
    BeginGpuScope(frame, GpuScope::ParticleMeshes);
    const ParticleMeshDrawResult drawn = Draw(frame, View);
    EndGpuScope(frame, GpuScope::ParticleMeshes);
    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
    {
        Instrumentation->Stats->ParticleMeshesDrawn = drawn.Drawn;
        Instrumentation->Stats->ParticleMeshDrawCalls = drawn.DrawCalls;
        Instrumentation->Stats->ParticleMeshUploadBytes = drawn.UploadBytes;
    }
}

void ParticleMeshRenderFeature::RecordView(const RenderFrame& frame, std::size_t, const RenderViewFrame& view,
                                           SceneViewDraws& draws)
{
    if (HasWork(view))
        draws.DrawCalls += Draw(frame, view).DrawCalls;
}

void ParticleMeshRenderFeature::Teardown()
{
    Pass.Teardown();
}
