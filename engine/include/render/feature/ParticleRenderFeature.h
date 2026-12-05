#pragma once

#include <graphics/vulkan/ParticlePass.h>
#include <render/extract/Camera.h>
#include <render/extract/ParticleExtraction.h>

// Draws the frame's extracted particles in the scene, after the meshes, so they
// test against the scene's depth and blend over everything already drawn,
// blended mesh surfaces included (docs/renderer/particles.md, "Ordering").
class ParticleRenderFeature : public IRenderFeature
{
public:
    ParticleRenderFeature(const CameraRenderData& camera, const ParticleRenderFrame& particles);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;

private:
    const CameraRenderData* Camera = nullptr;
    const ParticleRenderFrame* Particles = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    ParticlePass Pass;
};
