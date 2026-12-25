#pragma once

#include "authoring/AnatomyHangDrag.h"
#include "authoring/AnatomyPlacement.h"
#include "authoring/AnimationStageTool.h"
#include "handles/ValueHandles.h"
#include "viewport/PixelProjection.h"

#include <optional>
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
    bool Click(Vec2d at) override;
    bool Cancel() override;
    [[nodiscard]] bool ShowsJoints() const override { return false; }

private:
    [[nodiscard]] std::vector<ValueHandle> PartHandles();
    [[nodiscard]] const char* WhatAClickDoes(const PosedCharacter& posed, const Ray3d& ray, const AnatomyHit& on) const;
    void ShowHandles(const PixelProjection& view, AnimationStageMarks& marks);

    AnatomyAuthoring& Body;
    // As last shown; none while it is not.
    std::optional<PixelProjection> View;
    std::optional<Vec2d> Pointer;
    ValueHandles Handles;
    AnatomyHangDrag Hanging;
};
