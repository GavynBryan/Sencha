#pragma once

#include "input/InputEvent.h"
#include "input/InputRouter.h"

struct AnimationStageMarks;
class PixelProjection;

// What a lens does on the stage besides its card: draws over the character, and takes the pointer before it turns the
// view. One is shown at a time.
class IAnimationStageTool
{
public:
    virtual ~IAnimationStageTool() = default;

    // Once a frame it is shown.
    virtual void Show(const PixelProjection& view, AnimationStageMarks& marks) = 0;
    // No longer shown: what is in hand is put back.
    virtual void Hide() = 0;
    virtual InputConsumed OnInput(const InputEvent& event, PointerCapture& capture) = 0;
    // Something laid over the stage has the pointer, and no event says so.
    virtual void PointerLeft() {}
    // A press let go where it was, which nothing took. False leaves it to whatever else the stage picks.
    virtual bool Click(Vec2d at) = 0;
    // Puts back what is in hand; false when nothing is.
    virtual bool Cancel() = 0;
    // Whether the skeleton's joints are drawn and picked with it.
    [[nodiscard]] virtual bool ShowsJoints() const { return true; }
};
