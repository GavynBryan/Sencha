#include "AnimationStage.h"

#include "authoring/AnimationPreviewWorkspace.h"
#include "authoring/AnimationStageMarks.h"
#include "authoring/AnimationStageProperties.h"
#include "authoring/AnimationStageStrokes.h"
#include "authoring/AnimationStageTool.h"
#include "render/AnimationPreviewRenderFeature.h"

#include "input/SdlEventTranslation.h"
#include "presenters/ContentPicture.h"
#include "render/RenderFeatureDetach.h"
#include "viewport/PixelProjection.h"

#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <ui/UiService.h>

#include <optional>
#include <utility>
#include <variant>

namespace
{
constexpr float kPickRadius = 8.0f;
constexpr float kJointRadius = 3.0f;
constexpr float kPickedJointRadius = 5.0f;
} // namespace

AnimationStage::AnimationStage(Engine& engine, AnimationPreviewWorkspace& workspace)
    : EngineRef(engine)
    , Workspace(workspace)
{
    Viewport = AttachRenderFeature(
        engine, std::make_unique<AnimationPreviewRenderFeature>(engine.Content().Assets(), workspace.Viewport.Scene),
        "animation_preview");
    if (Viewport == nullptr)
        SetupProblem = "The animation preview did not set up, so the stage will not draw.";
    if (UiService* ui = engine.TryUi(); ui != nullptr && ui->IsReady())
        Picture = std::make_unique<ContentPicture>(*ui, "animation_stage");
    Router.AddHandler([this](const InputEvent& event, PointerCapture& capture) {
        return Tool != nullptr ? Tool->OnInput(event, capture) : InputConsumed::No;
    });
    Router.AddHandler([this](const InputEvent& event, PointerCapture& capture) { return OnInput(event, capture); });
}

// The preview borrows the scene the workspace extracts into.
AnimationStage::~AnimationStage()
{
    DetachRenderFeature(EngineRef, Viewport);
}

void AnimationStage::FrameNewSubject()
{
    // Framed once it can be: a mesh, or a skeleton alone.
    const AnimationAuditionSelection& audition = Workspace.Audition;
    const std::string& subject = audition.MeshPath.empty() ? audition.Session.SkeletonPath() : audition.MeshPath;
    if (FramedSubject != subject && Viewport->FrameSubject())
        FramedSubject = subject;
}

void AnimationStage::Frame()
{
    if (Viewport != nullptr)
        (void)Viewport->FrameSubject();
}

void AnimationStage::Show(const Rect2d& content, const Rect2d& clear)
{
    Content = content;
    if (Viewport == nullptr)
        return;
    FrameNewSubject();
    if (Picture == nullptr)
        return;
    Picture->Place(Content);
    if (!CanShowStage(Content))
        return;
    const float width = Content.Width();
    const float height = Content.Height();
    Viewport->Show(VkExtent2D{ static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height) },
                   Picture->Image());
    const PixelProjection view(Viewport->ViewCamera(width / height), Content);

    AnimationStageMarks marks;
    AppendJoints(view, marks);
    if (ShowPath && Workspace.Viewport.Source == AnimationViewportSource::Simulation)
        AppendPathStrokes(Workspace.Rig.Simulation,
                          ShownAnimationTick(Workspace.Rig.Simulation, Workspace.Rig.Navigation), marks.Strokes);
    if (Tool != nullptr)
    {
        if (const UiService* ui = EngineRef.TryUi(); ui != nullptr && ui->Capture().Mouse)
            Tool->PointerLeft();
        Tool->Show(view, marks);
    }
    Viewport->SetFills(std::move(marks.Fills));
    Viewport->SetStrokes(std::move(marks.Strokes));
    Picture->MarkDots(marks.Dots);
    Picture->MarkLabels(std::move(marks.Labels), clear);
}

bool AnimationStage::JointsShow() const
{
    return ShowJoints && (Tool == nullptr || Tool->ShowsJoints());
}

void AnimationStage::AppendJoints(const PixelProjection& view, AnimationStageMarks& marks)
{
    Joints.clear();
    if (!JointsShow())
        return;
    const std::vector<Mat4>& model = Workspace.Viewport.Model();
    AppendSkeletonStrokes(Workspace.Audition.Session.Skeleton(), model, marks.Strokes);
    Joints = ProjectAnimationJoints(model, view);
    for (const AnimationJointMarker& joint : Joints)
    {
        const bool picked = Workspace.Rig.Navigation.Joint == static_cast<int>(joint.Joint);
        marks.Dots.push_back({ .Centre = joint.Pixel,
                               .Radius = picked ? kPickedJointRadius : kJointRadius,
                               .Selected = picked });
    }
}

void AnimationStage::SetShown(bool shown)
{
    if (Picture != nullptr)
        Picture->SetShown(shown);
    if (!shown && Tool != nullptr)
        Tool->Hide();
}

void AnimationStage::MoveTo(UiSurfaceId content)
{
    if (Picture != nullptr)
        Picture->MoveTo(content);
}

void AnimationStage::Use(IAnimationStageTool* tool)
{
    if (tool == Tool)
        return;
    if (Tool != nullptr)
        Tool->Hide();
    Tool = tool;
}

bool AnimationStage::CancelDrag()
{
    return Tool != nullptr && Tool->Cancel();
}

void AnimationStage::Interrupt()
{
    (void)Router.Route(FocusLostEvent{});
    Orbit.Cancel();
}

void AnimationStage::HandlePlatformEvent(PlatformEventContext& ctx)
{
    if (ctx.Handled || Viewport == nullptr)
        return;
    if (const std::optional<InputEvent> event = TranslateSdlEvent(ctx.Event))
        ctx.Handled = Router.Route(*event) == InputConsumed::Yes;
}

InputConsumed AnimationStage::OnInput(const InputEvent& event, PointerCapture&)
{
    if (const auto* down = std::get_if<PointerDownEvent>(&event))
    {
        if (down->Button != MouseButton::Left || !Content.Contains(down->Position))
            return InputConsumed::No;
        Orbit.Press(down->Position);
        return InputConsumed::Yes;
    }
    if (const auto* move = std::get_if<PointerMoveEvent>(&event))
    {
        const std::optional<StageOrbitDrag::Turn> turn = Orbit.Move(move->Position, move->Delta);
        if (turn)
            Viewport->Orbit(turn->Yaw, turn->Pitch);
        return turn ? InputConsumed::Yes : InputConsumed::No;
    }
    if (const auto* up = std::get_if<PointerUpEvent>(&event))
    {
        if (up->Button != MouseButton::Left || !Orbit.IsHeld())
            return InputConsumed::No;
        if (Orbit.Release())
            Click(up->Position);
        return InputConsumed::Yes;
    }
    if (const auto* wheel = std::get_if<WheelEvent>(&event); wheel != nullptr && Content.Contains(wheel->Position))
    {
        Viewport->Zoom(wheel->Delta);
        return InputConsumed::Yes;
    }
    return InputConsumed::No;
}

void AnimationStage::Click(Vec2d at)
{
    if ((Tool != nullptr && Tool->Click(at)) || !JointsShow())
        return;
    const std::optional<std::uint32_t> hit = PickAnimationJoint(Joints, at, kPickRadius);
    Workspace.Rig.Navigation.Joint = hit ? static_cast<int>(*hit) : -1;
}
