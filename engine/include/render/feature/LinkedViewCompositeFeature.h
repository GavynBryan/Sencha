#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <render/LinkedViewFrame.h>
#include <render/extract/Camera.h>

#include <vector>

// Draws, in the scene and before the meshes, the surface of every aperture the
// main view sees: its linked view's image, or the flat surface.
// docs/renderer/linked-views.md, "The surface".
class LinkedViewCompositeFeature final : public IRenderFeature
{
public:
    LinkedViewCompositeFeature(const LinkedViewFrame& state, const CameraRenderData& camera);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;

private:
    const LinkedViewFrame& State;
    const CameraRenderData& Camera;
    const RenderInstrumentation* Instrumentation = nullptr;
    LinkedViewSurfacePass Pass;
    std::vector<LinkedViewSurfaceInstance> Surfaces;
};
