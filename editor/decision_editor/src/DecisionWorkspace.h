#pragma once

#include "DecisionWorkbench.h"
#include "actions/ActionContext.h"
#include "data/DataDocumentSheet.h"
#include "decision/DecisionLab.h"
#include "presenters/BoxMapPane.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/IWorkspace.h"
#include "workspaces/SelectionRevision.h"
#include "workspaces/TreeOutline.h"

#include <memory>
#include <string>

class ActionCatalog;
class DocumentSourceSet;
class Engine;
class ProblemList;
class ProjectFileSteps;
class PromptQueue;
struct ProjectDescriptor;

// The Behavior workspace (docs/editor/behavior-workspace.md): the states of whatever an agent decides with as boxes
// joined by its exits, each selected into a card of its own, beside what the agent would do in a moment set by hand.
class DecisionWorkspace final : public IWorkspace
{
public:
    DecisionWorkspace(Engine& engine, const ProjectDescriptor& project, ProjectVocabulary& vocabulary,
                      DocumentSourceSet& sources, DataDocumentStore& store, ProjectFileSteps* files,
                      PromptQueue& prompts, ActionCatalog& catalog, ProblemList& problems,
                      const DataSubtypeAuthoringSetup& authorings);
    ~DecisionWorkspace() override;

    DecisionWorkspace(const DecisionWorkspace&) = delete;
    DecisionWorkspace& operator=(const DecisionWorkspace&) = delete;

    void Tick(FrameUpdateContext& ctx) override;
    void SetVisible(bool visible) override;
    void MoveTo(const WorkspaceWindow& window) override { Pane.MoveTo(window); }
    void SetContentRect(const Rect2d& content) override { Pane.SetContentRect(content); }
    void SetClearRect(const Rect2d& clear) override { Pane.SetClearRect(clear); }
    [[nodiscard]] bool ClaimPlatformEvent(PlatformEventContext& ctx) override;
    void HandlePlatformEvent(PlatformEventContext& ctx) override;
    [[nodiscard]] bool OwnsDocument(const DocumentRef& document) const override { return Sheet.Owns(document); }
    void RevealDocument(const DocumentRef& document) override { ShowDocument(document.Key); }
    [[nodiscard]] ActionContext* Actions() override { return &ActionHandlers; }
    [[nodiscard]] WorkspaceDocumentFacet Document() const override { return Sheet.DocumentFacet(); }
    [[nodiscard]] WorkspaceLocationFacet Location() const override;
    void ShowDocument(std::string_view key) override { (void)Sheet.Show(key); }
    bool OpenAsset(const ProjectFile& file) override { return Sheet.Open(file.AssetPath); }
    [[nodiscard]] std::vector<WorkspaceResourceFacet> Resources() override;
    [[nodiscard]] WorkspaceSelectionFacet Selection() override;
    bool RevealProblem(const Problem& problem) override;
    [[nodiscard]] ExplorerTable* Explorers() override { return &ExplorerRows; }

private:
    void DefineActions(ActionCatalog& catalog);
    void DefineExplorers(ActionCatalog& catalog);
    void ShowMap();
    void PublishProblems();
    void RevealPart(std::string_view path);
    // Whatever is in hand let go of, and nothing it moved kept: a lost focus, a hidden tab.
    void Interrupt();
    // What to do while there is nothing on the map.
    [[nodiscard]] std::string EmptyNote() const;

    // Mutable, since asking where the work is reads the document when it has changed.
    mutable DecisionWorkbench Workbench;
    DataDocumentSheet Sheet;
    std::unique_ptr<DataProperties> PartFields;
    DecisionLab Lab;
    BoxMapPane Pane;
    DocumentSourceSet& Sources;
    ProblemList& Problems;
    ActionContext ActionHandlers;
    ExplorerTable ExplorerRows;
    TreeOutline ProfileOutline;
    TreeOutline PartOutline;
    SelectionRevision Subjects;
    bool Visible = false;
};
