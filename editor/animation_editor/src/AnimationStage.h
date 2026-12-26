#pragma once

#include "authoring/AnimationJointPicking.h"
#include "input/InputRouter.h"
#include "presenters/StageOrbit.h"

#include <math/geometry/2d/Rect2d.h>
#include <ui/UiSurface.h>

#include <memory>
#include <string>
#include <vector>

class AnimationPreviewRenderFeature;
class AnimationPreviewWorkspace;
class ContentPicture;
class Engine;
class IAnimationStageTool;
class PixelProjection;
struct AnimationStageMarks;
struct PlatformEventContext;

// The stage: the character's picture filling the workspace's content, what is drawn over it, and the pointer on it. A
// press goes to the shown lens's tool first; what that leaves turns the view, or picks a joint where it is let go.
class AnimationStage
{
public:
    AnimationStage(Engine& engine, AnimationPreviewWorkspace& workspace);
    ~AnimationStage();
    AnimationStage(const AnimationStage&) = delete;
    AnimationStage& operator=(const AnimationStage&) = delete;

    // Per frame it is seen, `content` in window pixels.
    void Show(const Rect2d& content, const Rect2d& clear);
    void SetShown(bool shown);
    void MoveTo(UiSurfaceId content);
    void HandlePlatformEvent(PlatformEventContext& ctx);
    // Frames whatever the stage shows.
    void Frame();

    // The lens's tool, or null; the one before puts back what it holds.
    void Use(IAnimationStageTool* tool);
    // Puts back what the tool holds; false when it holds nothing.
    bool CancelDrag();
    // Whatever the pointer holds on the stage ends, nothing of it kept.
    void Interrupt();

    // Why it will not draw; empty when it will.
    [[nodiscard]] const std::string& Problem() const { return SetupProblem; }

    bool ShowJoints = true;
    bool ShowPath = true;

private:
    void FrameNewSubject();
    void AppendJoints(const PixelProjection& view, AnimationStageMarks& marks);
    [[nodiscard]] bool JointsShow() const;
    InputConsumed OnInput(const InputEvent& event, PointerCapture& capture);
    void Click(Vec2d at);

    Engine& EngineRef;
    AnimationPreviewWorkspace& Workspace;
    AnimationPreviewRenderFeature* Viewport = nullptr;
    std::unique_ptr<ContentPicture> Picture;
    std::string SetupProblem;
    std::string FramedSubject;
    Rect2d Content{};
    IAnimationStageTool* Tool = nullptr;
    InputRouter Router;
    StageOrbitDrag Orbit;
    // The joints where they were drawn last, for picking.
    std::vector<AnimationJointMarker> Joints;
};
