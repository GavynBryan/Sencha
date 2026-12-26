#include "presenters/StageOrbit.h"

namespace
{
// Pixels: a smaller stage has no picture worth drawing.
constexpr float kMinimumStageSize = 8.0f;
// Radians per pixel dragged.
constexpr float kOrbitPerPixel = 0.01f;
} // namespace

bool CanShowStage(const Rect2d& content)
{
    return content.Width() >= kMinimumStageSize && content.Height() >= kMinimumStageSize;
}

void StageOrbitDrag::Press(Vec2d at)
{
    Gesture.Press({ .Position = at });
}

std::optional<StageOrbitDrag::Turn> StageOrbitDrag::Move(Vec2d at, Vec2d moved)
{
    (void)Gesture.Move({ .Position = at });
    if (!Gesture.IsDragging())
        return std::nullopt;
    return Turn{ .Yaw = moved.X * kOrbitPerPixel, .Pitch = -moved.Y * kOrbitPerPixel };
}

bool StageOrbitDrag::Release()
{
    return Gesture.Release(Gesture.PressPointer()) != GestureRecognizer::Result::None;
}
