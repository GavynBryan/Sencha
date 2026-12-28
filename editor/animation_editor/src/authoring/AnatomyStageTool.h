#pragma once

#include "authoring/AnatomyHangDrag.h"
#include "authoring/AnatomyPlacement.h"
#include "authoring/AnimationStageTool.h"
#include "handles/ValueHandles.h"
#include "viewport/PixelProjection.h"

#include <optional>
#include <span>
#include <vector>

struct AnatomyAuthoring;

// A body on the character: its parts and ghosts to click, and of the picked part its lengths, its joint and what it
// hangs from to drag.
class AnatomyStageTool final : public IAnimationStageTool
{
public:
    explicit AnatomyStageTool(AnatomyAuthoring& body);

    void Show(const PixelProjection& view, AnimationStageMarks& marks) override;
    void Hide() override;
    InputConsumed OnInput(const InputEvent& event, PointerCapture& capture) override;
    void PointerLeft() override;
    bool Click(Vec2d at) override;
    bool Cancel() override;
    [[nodiscard]] bool ShowsJoints() const override { return false; }

private:
    [[nodiscard]] std::vector<ValueHandle> PartHandles();
    [[nodiscard]] std::optional<AnatomyHit> PointedAt(const PosedCharacter& posed, const PixelProjection& view);
    void ShowBody(const PosedCharacter& posed, const PixelProjection& view, AnimationStageMarks& marks);
    // What a click does, on the pointer.
    void ShowOffer(const PosedCharacter& posed, const PixelProjection& view, const AnatomyHit& on,
                   AnimationStageMarks& marks);
    void ShowJoint(const PosedCharacter& posed, std::size_t part, const PixelProjection& view,
                   AnimationStageMarks& marks);
    // What a dragged number has come to, on its knob, over everything else that is said.
    static void ShowHandles(std::span<const HandleMarks> handles, bool hotAlone, const PixelProjection& view,
                            AnimationStageMarks& marks);

    AnatomyAuthoring& Body;
    // As last shown; none while it is not.
    std::optional<PixelProjection> View;
    std::optional<Vec2d> Pointer;
    ValueHandles Handles;
    AnatomyHangDrag Hanging;
};
