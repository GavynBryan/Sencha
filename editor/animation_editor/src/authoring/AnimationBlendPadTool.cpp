#include "authoring/AnimationBlendPadTool.h"

#include "authoring/AnimationBlendspacePad.h"
#include "authoring/AnimationPreviewWorkspace.h"
#include "viewport/PixelProjection.h"

#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace
{
// In window pixels, from the stage's corner.
constexpr float kMargin = 16.0f;
constexpr float kSize = 240.0f;
constexpr float kLineHeight = 64.0f;
} // namespace

void AnimationBlendPadTool::Show(const PixelProjection& view, AnimationStageMarks&)
{
    const AnimationPreviewSession& simulation = Workspace.Rig.Simulation;
    const bool simulates = Workspace.Viewport.Source == AnimationViewportSource::Simulation && simulation.IsOpen();
    const std::optional<AnimationBlendspaceView> space =
        simulates ? AnimationBlendspaceOn(simulation, Workspace.Rig.Navigation.Layer) : std::nullopt;
    if (!space)
    {
        Hide();
        return;
    }
    std::vector<PlanePadMark> marks;
    for (const AnimationBlendspaceMark& sample : space->Samples)
        marks.push_back({ .At = Vec2d(static_cast<float>(sample.U), static_cast<float>(sample.V)),
                          .Weight = sample.Weight,
                          .Label = sample.Label });
    const bool line = space->Axes < 2;
    const Rect2d region(view.Region().Position + Vec2d(kMargin, kMargin), Vec2d(kSize, line ? kLineHeight : kSize));
    std::string caption = space->AxisFact[0];
    if (!line)
        caption += " \xC3\x97 " + space->AxisFact[1];
    Pad.Show(region, marks, Vec2d(static_cast<float>(space->U), static_cast<float>(space->V)), std::move(caption), line);
}

void AnimationBlendPadTool::Hide()
{
    Pad.Hide();
    Release(false);
}

InputConsumed AnimationBlendPadTool::OnInput(const InputEvent& event, PointerCapture& capture)
{
    if (const auto* down = std::get_if<PointerDownEvent>(&event);
        down != nullptr && down->Button == MouseButton::Left && Now == Phase::Resting && Pad.Contains(down->Position))
    {
        Workspace.Rig.Scenario.BeginEdit();
        Now = Phase::Held;
        capture.Acquire(PointerCaptureKind::Exclusive);
        Captured.emplace(capture);
        DragTo(down->Position);
        return InputConsumed::Yes;
    }
    if (std::holds_alternative<FocusLostEvent>(event))
        Release(false);
    if (Now != Phase::Held)
        return InputConsumed::No;
    if (const auto* move = std::get_if<PointerMoveEvent>(&event))
        DragTo(move->Position);
    else if (const auto* up = std::get_if<PointerUpEvent>(&event); up != nullptr && up->Button == MouseButton::Left)
        Release(true);
    else
        return InputConsumed::No;
    return InputConsumed::Yes;
}

void AnimationBlendPadTool::DragTo(Vec2d windowPoint)
{
    const Vec2d at = Pad.ValueAt(windowPoint);
    (void)PlaceAnimationBlendspacePoint(Workspace.Rig.Simulation, Workspace.Rig.Navigation.Layer, at.X, at.Y);
}

bool AnimationBlendPadTool::Cancel()
{
    const bool held = Now == Phase::Held;
    Release(false);
    return held;
}

void AnimationBlendPadTool::Release(bool keep)
{
    if (Now != Phase::Held)
        return;
    if (Captured && Captured->HeldBySelf())
        Captured->Release();
    Captured.reset();
    Now = Phase::Resting;
    if (keep)
        Workspace.Rig.Scenario.CommitEdit();
    else
        Workspace.Rig.Scenario.CancelEdit();
}
