#pragma once

#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "data/DataSubtypeAuthoring.h"
#include "map/BoxMapCanvas.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/IWorkspace.h"
#include "workspaces/SelectionRevision.h"
#include "workspaces/TreeOutline.h"

#include <math/geometry/2d/Rect2d.h>

#include <cstdint>
#include <memory>
#include <string>

class DataCreation;
class DataDocumentSheet;
class DataDocumentStore;
class DataProperties;
class DocumentSourceSet;
class Engine;
class Game;
class LogicGraphReadings;
class LogicRehearsalDesk;
class LogicReplayDesk;
class LogicWorkbench;
class MapSurface;
class ProblemList;
class ProjectFileSteps;
class PromptQueue;
struct ProjectDescriptor;

// A new graph, asked where first.
[[nodiscard]] ActionDefinition NewLogicGraphAction();

// The Kairo workspace (docs/editor/kairo-workspace.md): a logic graph's states as boxes joined by its exits, and
// inside a state its steps joined by wires, each selected into a card of its own.
class KairoWorkspace final : public IWorkspace
{
public:
    // `module` is the project's, null when it did not load.
    KairoWorkspace(Engine& engine, const ProjectDescriptor& project, Game* module, LogicGraphReadings& readings,
                   DocumentSourceSet& sources, DataDocumentStore& store, ProjectFileSteps* files, PromptQueue& prompts,
                   ActionCatalog& catalog, ProblemList& problems, const DataSubtypeAuthoringSetup& authorings);
    ~KairoWorkspace() override;

    KairoWorkspace(const KairoWorkspace&) = delete;
    KairoWorkspace& operator=(const KairoWorkspace&) = delete;

    void Tick(FrameUpdateContext& ctx) override;
    void SetVisible(bool visible) override;
    void MoveTo(const WorkspaceWindow& window) override;
    void SetContentRect(const Rect2d& content) override { Ground.All = content; }
    void SetClearRect(const Rect2d& clear) override { Ground.Clear = clear; }
    [[nodiscard]] bool ClaimPlatformEvent(PlatformEventContext& ctx) override;
    void HandlePlatformEvent(PlatformEventContext& ctx) override;
    [[nodiscard]] bool OwnsDocument(const DocumentRef& document) const override;
    void RevealDocument(const DocumentRef& document) override;
    [[nodiscard]] ActionContext* Actions() override { return &ActionHandlers; }
    [[nodiscard]] WorkspaceDocumentFacet Document() const override;
    [[nodiscard]] WorkspaceLocationFacet Location() const override;
    void ShowDocument(std::string_view key) override;
    bool OpenAsset(const ProjectFile& file) override;
    [[nodiscard]] std::vector<WorkspaceResourceFacet> Resources() override;
    [[nodiscard]] WorkspaceSelectionFacet Selection() override;
    bool RevealProblem(const Problem& problem) override;
    [[nodiscard]] ExplorerTable* Explorers() override { return &ExplorerRows; }
    // Of the recording of play, or the rehearsal, that is open.
    [[nodiscard]] IWorkspaceTimeline* Timeline() override;

private:
    enum class CardSubject : std::uint8_t
    {
        Graph,
        Creating,
    };
    // What the canvas was last given.
    struct Showing
    {
        std::uint64_t Map = 0;
        std::uint64_t Played = 0;
        std::uint64_t Place = 0;
        MapGround Ground{};
        float Scale = 0.0f;
    };

    void DefineActions(ActionCatalog& catalog);
    void DefineEdits(ActionCatalog& catalog);
    void DefineExplorers(ActionCatalog& catalog);
    void ShowMap();
    void PublishProblems();
    bool OpenGraph(const std::string& path);
    void ChooseElement(std::string_view key, ExplorerChoice choice);
    void RevealElement(std::string_view key);
    // Of what is selected, without what a recording of play or a rehearsal says of it.
    [[nodiscard]] WorkspaceSelectionFacet SelectedInGraph();
    // Out of whatever is innermost: what is selected, then the state.
    void StepBack();
    // Whatever is in hand let go of, and nothing it moved kept: a lost focus, a hidden tab.
    void Interrupt();
    // What to do while there is nothing on the map.
    [[nodiscard]] std::string EmptyNote() const;

    std::unique_ptr<LogicWorkbench> Workbench;
    std::unique_ptr<DataDocumentSheet> Sheet;
    std::unique_ptr<DataProperties> PartFields;
    std::unique_ptr<DataCreation> Creation;
    std::unique_ptr<LogicReplayDesk> Replays;
    std::unique_ptr<LogicRehearsalDesk> Rehearsals;
    BoxMapCanvas Canvas;
    Showing Shown;
    std::unique_ptr<MapSurface> Surface;
    DocumentSourceSet& Sources;
    ProblemList& Problems;
    ActionContext ActionHandlers;
    ExplorerTable ExplorerRows;
    TreeOutline GraphOutline;
    TreeOutline ElementOutline;
    TreeOutline StepOutline;
    CardSubject Subject = CardSubject::Graph;
    SelectionRevision Subjects;
    // What was selected elsewhere than on the map is to be brought into view.
    bool Revealing = false;
    MapGround Ground{};
    bool Visible = false;
};
