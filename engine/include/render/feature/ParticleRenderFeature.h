#pragma once

#include <graphics/vulkan/ParticlePass.h>
#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>

// Draws a view's extracted particles in the scene, after the meshes, so they
// test against the scene's depth and blend over everything already drawn,
// blended mesh surfaces included (docs/renderer/particles.md, "Ordering").
class ParticleRenderFeature : public IRenderFeature, public ISceneViewContent
{
public:
    explicit ParticleRenderFeature(const RenderViewFrame& view);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

private:
    [[nodiscard]] static bool HasWork(const RenderViewFrame& view);

    const RenderViewFrame& View;
    const RenderInstrumentation* Instrumentation = nullptr;
    ParticlePass Pass;
};
