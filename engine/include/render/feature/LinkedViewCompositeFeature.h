#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <render/LinkedViewFrame.h>
#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>

#include <vector>

// Draws, before the meshes, the surface of every aperture a view sees: in the
// main view each chosen view's image or the flat surface, in a linked view the
// flat surface. docs/renderer/linked-views.md, "The surface".
class LinkedViewCompositeFeature final : public IRenderFeature, public ISceneViewContent
{
public:
    LinkedViewCompositeFeature(const LinkedViewFrame& state, const RenderViewFrame& main);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    void RecordView(const RenderFrame& frame, const RenderViewFrame& view, SceneViewDraws& draws) override;

private:
    const LinkedViewFrame& State;
    const RenderViewFrame& Main;
    const RenderInstrumentation* Instrumentation = nullptr;
    LinkedViewSurfacePass Pass;
    std::vector<LinkedViewSurfaceInstance> Surfaces;
};
