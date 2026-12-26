#pragma once

#include "authoring/AnimationStageTool.h"
#include "presenters/PlanePad.h"

#include <cstdint>
#include <optional>

class AnimationPreviewWorkspace;
class UiService;

// The blendspace the selected layer plays, as a pad in the stage's corner while the simulation is what shows. Its
// point's whole drag is one edit to the scenario.
class AnimationBlendPadTool final : public IAnimationStageTool
{
public:
    AnimationBlendPadTool(UiService& ui, AnimationPreviewWorkspace& workspace) : Pad(ui), Workspace(workspace) {}

    void MoveTo(UiSurfaceId content) { Pad.MoveTo(content); }

    void Show(const PixelProjection& view, AnimationStageMarks& marks) override;
    void Hide() override;
    InputConsumed OnInput(const InputEvent& event, PointerCapture& capture) override;
    bool Click(Vec2d) override { return false; }
    bool Cancel() override;

private:
    enum class Phase : std::uint8_t
    {
        Resting,
        Held,
    };

    void DragTo(Vec2d windowPoint);
    void Release(bool keep);

    PlanePad Pad;
    AnimationPreviewWorkspace& Workspace;
    Phase Now = Phase::Resting;
    std::optional<PointerCapture> Captured;
};
