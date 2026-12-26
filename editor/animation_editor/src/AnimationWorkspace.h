#pragma once

#include "authoring/AnimationLens.h"

#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "data/DataSubtypeAuthoring.h"
#include "prompts/PromptQueue.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/IWorkspace.h"
#include "workspaces/WorkspaceTimeline.h"
#include "workspaces/TreeOutline.h"

#include <math/geometry/2d/Rect2d.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ActionCatalog;
class AnimationAuditionProperties;
class AnimationBoneProperties;
class AnimationLabProperties;
class AnimationLenses;
class AnimationMigrationProperties;
class AnimationRigCreation;
class AnimationScenarioBatchProperties;
class AnimationRecordingProperties;
class AnimationRigReportProperties;
class AnimationScenarioProperties;
class AnimationStage;
class AnimationTimeline;
class AnimationPreviewWorkspace;
class DataCreation;
class DataDocumentSheet;
class DataDocumentStore;
class DocumentSourceSet;
class Engine;
class Game;
class ProblemList;
class ProjectFileSteps;
class PromptQueue;
struct Problem;
struct ProjectDescriptor;

// A new rig, its parts asked for first.
[[nodiscard]] ActionDefinition NewRigAction();

// The animation workspace (docs/editor/animation-workspace.md): rigs, clips and
// their events authored against a live preview on a stage that fills the
// window. The game module is used only for its vocabulary; its game never runs.
class AnimationWorkspace final : public IWorkspace, public IWorkspaceTimeline
{
public:
    AnimationWorkspace(Engine& engine, const ProjectDescriptor& project, Game* module, DocumentSourceSet& sources,
                       DataDocumentStore& store, ProjectFileSteps* files, PromptQueue& prompts, ActionCatalog& catalog,
                       ProblemList& problems, const DataSubtypeAuthoringSetup& authorings);
    ~AnimationWorkspace() override;

    AnimationWorkspace(const AnimationWorkspace&) = delete;
    AnimationWorkspace& operator=(const AnimationWorkspace&) = delete;

    void Tick(FrameUpdateContext& ctx) override;
    void SetVisible(bool visible) override;
    [[nodiscard]] bool ClaimPlatformEvent(PlatformEventContext& ctx) override;
    void HandlePlatformEvent(PlatformEventContext& ctx) override;
    void MoveTo(const WorkspaceWindow& window) override;
    void SetContentRect(const Rect2d& content) override { ContentRect = content; }
    void SetClearRect(const Rect2d& clear) override { ClearRect = clear; }
    [[nodiscard]] bool OwnsDocument(const DocumentRef& document) const override;
    void RevealDocument(const DocumentRef& document) override;
    [[nodiscard]] ActionContext* Actions() override { return &ActionHandlers; }
    [[nodiscard]] WorkspaceDocumentFacet Document() const override;
    [[nodiscard]] WorkspaceOperationFacet Operation() override;
    void ShowDocument(std::string_view key) override;
    bool OpenAsset(const ProjectFile& file) override;
    [[nodiscard]] WorkspaceViewFacet Viewing() const override;
    [[nodiscard]] std::vector<WorkspaceResourceFacet> Resources() override;
    [[nodiscard]] WorkspaceSelectionFacet Selection() override;
    [[nodiscard]] IWorkspaceTimeline* Timeline() override { return this; }
    [[nodiscard]] WorkspaceTimelineFacet Facet() override;
    bool RevealProblem(const Problem& problem) override;
    void Scrub(double time, TimelineDrag drag) override;
    void MoveMark(std::string_view key, double time, TimelineDrag drag) override;
    void Pick(std::string_view key) override;
    [[nodiscard]] ExplorerTable* Explorers() override { return &ExplorerRows; }

private:
    // What the card is about when no joint is picked.
    enum class CardSubject : std::uint8_t
    {
        Stage,
        NewRig,
        Document,
        NewDocument,
        Lens,
        Run,
    };
    // A run the workspace does over the project or the rig, shown as a sheet.
    enum class RunKind : std::uint8_t
    {
        Lab,
        Batch,
        Migration,
        Recording,
    };
    struct RunView
    {
        RunKind Kind;
        std::string_view Action;
        std::string_view Label;
        std::string_view Title;
        IPropertySource* Source = nullptr;
        std::function<void()> Opened = {};
    };

    void RegisterCommands();
    void DefineActions(ActionCatalog& catalog);
    void DefineDocumentActions(ActionCatalog& catalog);
    void DefineExplorers(ActionCatalog& catalog);
    void DefineTransport(ActionCatalog& catalog);
    void DefineLenses(ActionCatalog& catalog);
    void DefineNameDeclaration(ActionCatalog& catalog);
    void DefineRuns(ActionCatalog& catalog);
    // Pausing the preview and dropping an open edit: what a focus loss and a
    // tab sent to the background both mean.
    void Interrupt();
    // The card about `subject`, with no joint picked.
    void ShowCard(CardSubject subject);
    void ShowLens(AnimationLens lens);
    void ShowRun(RunKind kind);
    [[nodiscard]] const RunView& RunOf(RunKind kind) const;
    bool OpenDocument(const std::string& path);
    void OpenRig(const std::string& path);
    // The document Close and the dial's current mark are about, first: the lens's, the card's data document, or the
    // open rig's scenario. Save writes any others with it.
    [[nodiscard]] std::vector<DocumentRef> EditedDocuments() const;
    // Whether the card is about a document Close can close.
    [[nodiscard]] bool CanClose() const;
    void CloseEditedDocument();
    void CloseEvents(const DocumentRef& events);
    // The rig's and the scenario's problems, republished when they change.
    void PublishProblems();

    Engine& EngineRef;
    DocumentSourceSet& Sources;
    DataDocumentStore& Store;
    std::unique_ptr<AnimationPreviewWorkspace> Workspace;
    std::unique_ptr<AnimationLenses> Lenses;
    // Shows a tool of Lenses, so it goes first.
    std::unique_ptr<AnimationStage> Stage;
    std::unique_ptr<AnimationBoneProperties> Bone;
    std::unique_ptr<AnimationRigReportProperties> RigReport;
    std::unique_ptr<AnimationScenarioBatchProperties> Batch;
    std::unique_ptr<AnimationMigrationProperties> Migration;
    std::unique_ptr<AnimationRecordingProperties> Recording;
    std::unique_ptr<AnimationLabProperties> LabSheet;
    RunKind ShownRun = RunKind::Batch;
    std::vector<RunView> Runs;
    ProblemList& Problems;
    std::string ProblemSignature;
    // Names the rig's content uses that nothing declares, as of ProblemSignature.
    std::vector<std::string> Undeclared;
    std::string DeclareError;
    std::unique_ptr<AnimationTimeline> Clock;
    std::unique_ptr<AnimationAuditionProperties> Audition;
    std::unique_ptr<AnimationScenarioProperties> Scenario;
    std::unique_ptr<AnimationRigCreation> Creation;
    std::unique_ptr<DataDocumentSheet> Sheet;
    std::unique_ptr<DataCreation> NewDocument;
    PromptQueue::Asker Prompts;
    CardSubject Subject = CardSubject::Stage;
    TreeOutline ContentOutline;
    TreeOutline RigOutline;
    TreeOutline SkeletonOutline;
    ActionContext ActionHandlers;
    ExplorerTable ExplorerRows;
    Rect2d ContentRect{};
    Rect2d ClearRect{};
    bool Visible = false;
};
