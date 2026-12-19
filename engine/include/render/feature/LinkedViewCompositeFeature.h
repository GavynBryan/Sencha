#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <graphics/RenderFeature.h>
#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <render/LinkedViewFrame.h>
#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>

#include <cstdint>
#include <vector>

class Logger;

// Draws, before the meshes, the surface of every aperture a view sees: the image of
// each view seen in it, or the flat surface. docs/renderer/linked-views.md, "The surface".
class LinkedViewCompositeFeature final : public IRenderFeature, public ISceneViewContent
{
public:
    LinkedViewCompositeFeature(const LinkedViewFrame& state, const RenderViewFrame& main);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

private:
    // Ends the frame's tally of surfaces asked for and not drawn: counts them and logs once at each end of a run.
    void ReportMissingSurfaces();

    const LinkedViewFrame& State;
    const RenderViewFrame& Main;
    const RenderInstrumentation* Instrumentation = nullptr;
    Logger* Log = nullptr;
    // Over every view recorded since the last report: the main view's last.
    std::uint32_t MissingSurfaces = 0;
    RepeatedFailureLog MissingRuns;
    LinkedViewSurfacePass Pass;
    std::vector<LinkedViewSurfaceInstance> Surfaces;
};
