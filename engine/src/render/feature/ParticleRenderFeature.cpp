#include <render/feature/ParticleRenderFeature.h>

#include <profiling/RenderStats.h>

ParticleRenderFeature::ParticleRenderFeature(const RenderViewFrame& view)
    : View(view)
{
}

bool ParticleRenderFeature::Setup(const RenderFeatureServices& services)
{
    Instrumentation = services.Instrumentation;
    Pass.Setup(*services.Backend);
    return true;
}

bool ParticleRenderFeature::HasWork(const RenderViewFrame& view)
{
    return !view.Particles.Instances.empty() || view.Particles.ParticlesOverBudget > 0;
}

SceneReads ParticleRenderFeature::ReadsOfScene() const
{
    return { .Depth = View.Particles.SoftParticles > 0 && !DrawsDebugView(View.Lights) };
}

void ParticleRenderFeature::OnDraw(const RenderFrame& frame)
{
    if (!HasWork(View))
        return;
    BeginGpuScope(frame, GpuScope::Particles);
    const ParticleDrawResult drawn = Pass.Draw(*frame.Backend, View.Camera, View.Lights, View.Particles);
    EndGpuScope(frame, GpuScope::Particles);
    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
    {
        Instrumentation->Stats->ParticlesDrawn = drawn.Drawn;
        Instrumentation->Stats->ParticleDrawCalls = drawn.DrawCalls;
        Instrumentation->Stats->ParticleUploadBytes = drawn.UploadBytes;
    }
}

void ParticleRenderFeature::RecordView(const RenderFrame& frame, std::size_t, const RenderViewFrame& view,
                                       SceneViewDraws& draws)
{
    if (HasWork(view))
        draws.DrawCalls += Pass.Draw(*frame.Backend, view.Camera, view.Lights, view.Particles).DrawCalls;
}

void ParticleRenderFeature::Teardown()
{
    Pass.Teardown();
}
