#include <render/feature/ParticleRenderFeature.h>

#include <profiling/RenderStats.h>

ParticleRenderFeature::ParticleRenderFeature(const CameraRenderData& camera, const ParticleRenderFrame& particles)
    : Camera(&camera)
    , Particles(&particles)
{
}

bool ParticleRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    Pass.Setup(*services.Backend);
    return true;
}

void ParticleRenderFeature::OnDraw(const RenderFrame& frame)
{
    if (Particles->Instances.empty() && Particles->ParticlesOverBudget == 0)
        return;
    BeginGpuScope(frame, GpuScope::Particles);
    const ParticleDrawResult drawn = Pass.Draw(*frame.Backend, Camera->ViewProjection, *Particles);
    EndGpuScope(frame, GpuScope::Particles);
    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
    {
        Instrumentation->Stats->ParticlesDrawn = drawn.Drawn;
        Instrumentation->Stats->ParticleDrawCalls = drawn.DrawCalls;
        Instrumentation->Stats->ParticleUploadBytes = drawn.UploadBytes;
    }
}

void ParticleRenderFeature::Teardown()
{
    Pass.Teardown();
}
