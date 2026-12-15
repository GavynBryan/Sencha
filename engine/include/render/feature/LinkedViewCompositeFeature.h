#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <render/LinkedViewFrame.h>
#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>

#include <span>
#include <vector>

// Draws, before the meshes, the surface of every aperture a view sees: the image of
// each view seen in it, or the flat surface. docs/renderer/linked-views.md, "The surface".
class LinkedViewCompositeFeature final : public IRenderFeature, public ISceneViewContent
{
public:
    // `views` are the frame's view records, the main view first.
    LinkedViewCompositeFeature(const LinkedViewFrame& state, std::span<const RenderViewFrame> views);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

private:
    const LinkedViewFrame& State;
    std::span<const RenderViewFrame> Views;
    const RenderInstrumentation* Instrumentation = nullptr;
    LinkedViewSurfacePass Pass;
    std::vector<LinkedViewSurfaceInstance> Surfaces;
};
