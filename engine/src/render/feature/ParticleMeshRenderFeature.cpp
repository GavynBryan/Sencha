#include <render/feature/ParticleMeshRenderFeature.h>

#include <profiling/RenderStats.h>

ParticleMeshRenderFeature::ParticleMeshRenderFeature(const CameraRenderData& camera, const RenderLightSet& lights,
                                                     const ParticleRenderFrame& particles)
    : Camera(&camera)
    , Lights(&lights)
    , Particles(&particles)
{
}

bool ParticleMeshRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    Pass.Setup(*services.Backend);
    return true;
}

void ParticleMeshRenderFeature::OnDraw(const RenderFrame& frame)
{
    if (Particles->MeshInstances.empty() && Particles->MeshParticlesOverBudget == 0
        && Particles->MeshParticlesUnresolved == 0)
        return;
    const ParticleMeshPushConstants push{
        .ViewProjection = Camera->ViewProjection,
        .AmbientSky = Vec4(Lights->AmbientSky.X, Lights->AmbientSky.Y, Lights->AmbientSky.Z, 0.0f),
        .AmbientGround = Vec4(Lights->AmbientGround.X, Lights->AmbientGround.Y, Lights->AmbientGround.Z,
                              Lights->MinAmbient),
    };
    BeginGpuScope(frame, GpuScope::ParticleMeshes);
    const ParticleMeshDrawResult drawn = Pass.Draw(*frame.Backend, push, *Particles);
    EndGpuScope(frame, GpuScope::ParticleMeshes);
    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
    {
        Instrumentation->Stats->ParticleMeshesDrawn = drawn.Drawn;
        Instrumentation->Stats->ParticleMeshDrawCalls = drawn.DrawCalls;
        Instrumentation->Stats->ParticleMeshUploadBytes = drawn.UploadBytes;
    }
}

void ParticleMeshRenderFeature::Teardown()
{
    Pass.Teardown();
}
