#pragma once

#include <graphics/vulkan/SkyGradientPass.h>
#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>

// The background that agrees with the ambient light of these settings.
[[nodiscard]] SkyGradientParams SkyGradientOf(const RenderLightSet& lights);

//=============================================================================
// SkyRenderFeature
//
// IRenderFeature that draws the background gradient. Runs in
// RenderPhase::MainColor; the mesh feature declares a dependency on it, since
// the pass fills the whole view without a depth test.
//
// The bridge, and the only place that decides where the gradient's colours come
// from. The pass takes a matrix and two colours; this reads them off the view's
// light set, which is where the cvars land today and where an authored
// environment record would land tomorrow.
//=============================================================================
class SkyRenderFeature : public IRenderFeature, public ISceneViewContent
{
public:
    explicit SkyRenderFeature(const RenderViewFrame& view);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

private:
    const RenderViewFrame& View;
    SkyGradientPass Pass;
};
