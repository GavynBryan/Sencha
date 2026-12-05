#pragma once

#include <graphics/vulkan/ParticleMeshPass.h>
#include <render/extract/Camera.h>
#include <render/extract/ParticleExtraction.h>
#include <render/RenderLight.h>

// Draws the frame's mesh particles in the scene, opaque, before the meshes'
// blended surfaces, so a particle behind glass is seen through it
// (docs/renderer/particles.md, "Mesh particles").
class ParticleMeshRenderFeature : public IRenderFeature
{
public:
    ParticleMeshRenderFeature(const CameraRenderData& camera, const RenderLightSet& lights,
                              const ParticleRenderFrame& particles);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;

private:
    const CameraRenderData* Camera = nullptr;
    const RenderLightSet* Lights = nullptr;
    const ParticleRenderFrame* Particles = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    ParticleMeshPass Pass;
};
