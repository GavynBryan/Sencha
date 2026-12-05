#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <render/LinkedViewFrame.h>
#include <render/extract/Camera.h>

#include <vector>

// Draws, in the scene, the surface of every aperture the main view sees: the
// linked view's image where one was drawn, the flat surface where none was.
// Depth tested and written before the meshes, so opaque surfaces in front of an
// aperture cover it, the recess behind it is hidden, and blended surfaces and
// particles draw over it afterwards. docs/renderer/linked-views.md.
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
