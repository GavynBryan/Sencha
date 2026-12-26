#pragma once

#include "authoring/AnatomyLens.h"
#include "authoring/AnimationBlendProperties.h"
#include "authoring/AnimationEventLens.h"
#include "authoring/AnimationFactProperties.h"
#include "authoring/AnimationFlowProperties.h"
#include "authoring/AnimationLayerProperties.h"
#include "authoring/AnimationLens.h"
#include "authoring/AnimationRequestProperties.h"
#include "authoring/AnimationRootMotionProperties.h"
#include "authoring/AnimationRuleProperties.h"

#include "workspaces/facets/OperationFacet.h"

#include <ui/UiSurface.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ActionCatalog;
class ActionContext;
class AnimationBlendPadTool;
class AnimationPreviewWorkspace;
class IAnimationStageTool;
class ProjectFileSteps;
class UiService;
struct AnimationLanePick;
struct RuntimeAssets;

// The lenses: what each puts on the card, the deck and the stage, and which of them is shown.
class AnimationLenses
{
public:
    // What a lens shows: its card when it is up (none falls back to the stage's), the deck's lanes and marks, what a
    // pick on its lane names, what is dragged on the stage, the document it edits with any others saved along with it,
    // what Delete acts on, and a step back within its card before Escape.
    struct View
    {
        AnimationLens Lens;
        std::string_view Action;
        std::string_view Label;
        std::string_view Hint;
        std::function<std::optional<WorkspaceSelectionFacet>()> Card;
        std::function<void(std::vector<TimelineLane>&)> Lanes = {};
        std::function<std::vector<TimelineMark>(double end)> Marks = {};
        std::function<void(const AnimationLanePick&)> Picked = {};
        std::function<std::vector<DocumentRef>()> Documents = {};
        std::function<bool()> CanDelete = {};
        std::function<void()> Delete = {};
        std::function<bool()> StepBack = {};
        IAnimationStageTool* Tool = nullptr;
    };

    // `ui` and `files` may be null: no pad, and no file made or put away by an undo.
    AnimationLenses(AnimationPreviewWorkspace& workspace, RuntimeAssets& assets, UiService* ui, ProjectFileSteps* files,
                    std::function<void(const std::string&)> openDocument);
    ~AnimationLenses();
    AnimationLenses(const AnimationLenses&) = delete;
    AnimationLenses& operator=(const AnimationLenses&) = delete;

    // One action a lens, in their order; `show` is what each does.
    void Offer(ActionCatalog& catalog, ActionContext& actions, std::function<void(AnimationLens)> show);
    void Show(AnimationLens lens);
    [[nodiscard]] AnimationLens Shown() const { return Shown_; }
    [[nodiscard]] const View& ShownView() const { return Of(Shown_); }
    [[nodiscard]] WorkspaceOperationFacet Operation() const;
    void Pick(const AnimationLanePick& pick);

    void MoveTo(UiSurfaceId content);

    [[nodiscard]] AnimationEventLens& Events() { return EventLens; }
    // Whether a document is the open rig's anatomy, which Body shows and no sheet needs to.
    [[nodiscard]] bool ShowsOnBody(const DocumentRef& document) const;

private:
    [[nodiscard]] const View& Of(AnimationLens lens) const;
    [[nodiscard]] std::vector<View> SimulationViews();
    [[nodiscard]] std::vector<View> AuthoringViews();

    AnimationPreviewWorkspace& Workspace;
    AnimationRuleProperties RuleCard;
    AnimationLayerProperties LayerCard;
    AnimationFlowProperties FlowCard;
    AnimationBlendProperties BlendCard;
    AnimationRootMotionProperties RootMotionCard;
    AnimationFactProperties FactCard;
    AnimationRequestProperties RequestCard;
    AnimationEventLens EventLens;
    AnatomyLens BodyLens;
    // Null without a UI to draw it.
    std::unique_ptr<AnimationBlendPadTool> BlendPad;
    std::vector<View> Views;
    AnimationLens Shown_ = AnimationLens::Rules;
};
