#include "KairoWorkspace.h"

#include "LogicExplorers.h"
#include "LogicWorkbench.h"
#include "logic/LogicGraphElementRows.h"
#include "map/LogicMapKeys.h"

#include "actions/ActionOffer.h"
#include "data/DataCreation.h"
#include "data/DataDocument.h"
#include "data/DataDocumentSheet.h"
#include "data/DataProperties.h"
#include "documents/DocumentSourceSet.h"
#include "input/SdlEventTranslation.h"
#include "presenters/MapSurface.h"
#include "problems/ProblemList.h"
#include "recording/PlayRecordingFolder.h"
#include "rehearsal/LogicRehearsalDesk.h"
#include "rehearsal/RehearsalCheck.h"
#include "replay/LogicReplayDesk.h"
#include "project/GameConfiguration.h"
#include "project/Project.h"
#include "vocabulary/GameVocabulary.h"
#include "text/PathLeaf.h"
#include "ui/EditorUiStyle.h"
#include "workspaces/ProjectFileNodes.h"
#include "workspaces/WorkspaceWindow.h"

#include <app/Engine.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <core/json/JsonParser.h>
#include <logic/graph/LogicGraphDesc.h>
#include <ui/UiService.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <utility>

namespace
{
constexpr std::string_view kProblemSource = "kairo";
constexpr std::string_view kGraphsExplorer = "logic_graphs";
constexpr std::string_view kElementsExplorer = "logic_elements";
constexpr std::string_view kStepsExplorer = "logic_steps";
constexpr std::string_view kAddState = "logic.state.add";
constexpr std::string_view kStartHere = "logic.state.start";
constexpr std::string_view kLayOut = "logic.lay_out";
constexpr std::string_view kClose = "logic.close";
constexpr std::string_view kCheck = "logic.check";

// Somewhere to begin, which is all a graph needs to run.
constexpr std::string_view kNewGraph =
    R"({ "states": [{ "key": "running", "steps": [{ "key": "begin", "on_enter": true }] }] })";
} // namespace

ActionDefinition NewLogicGraphAction()
{
    return { .Id = "logic.new", .Label = "New Logic Graph", .Category = "File",
             .DefaultChords = { { SDLK_N, { .Ctrl = true } } } };
}

KairoWorkspace::KairoWorkspace(Engine& engine, const ProjectDescriptor& project, Game* module, LogicGraphReadings& readings,
                               DocumentSourceSet& sources, DataDocumentStore& store, ProjectFileSteps* files,
                               PromptQueue& prompts, ActionCatalog& catalog, ProblemList& problems,
                               const DataSubtypeAuthoringSetup& authorings)
    : Sources(sources)
    , Problems(problems)
{
    std::vector<std::filesystem::path> roots;
    for (const std::string& root : project.ContentRoots)
        roots.emplace_back(root);
    Workbench = std::make_unique<LogicWorkbench>(readings, store, std::move(roots));
    Sheet = std::make_unique<DataDocumentSheet>(Workbench->Documents, prompts, authorings, files);
    PartFields = Sheet->FieldsWithin([this] { return Workbench->Graph(); }, [this] { return Workbench->ShownPath(); });
    Creation = std::make_unique<DataCreation>(
        [] { return std::vector<std::string>{ "Logic graph" }; },
        [this](const std::string&, const std::string& path, std::string& error) {
            const std::optional<JsonValue> data = JsonParse(kNewGraph);
            if (Workbench->Documents.Create(kLogicGraphType, path, error, &*data) == nullptr)
                return false;
            Workbench->Refresh();
            Subject = CardSubject::Graph;
            return true;
        });
    if (UiService* ui = engine.TryUi(); ui != nullptr && ui->IsReady())
        Surface = std::make_unique<MapSurface>(*ui);
    Replays = std::make_unique<LogicReplayDesk>(LogicReplayDesk::Host{
        .Workbench = *Workbench,
        .Prompts = prompts,
        .Folder = PlayRecordingFolder(engine.Config(), project.Name),
        .OpenGraph = [this](const std::string& asset) { return OpenGraph(asset); },
        .Reveal = [this](std::string_view key) { RevealElement(key); },
    });
    Rehearsals = std::make_unique<LogicRehearsalDesk>(LogicRehearsalDesk::Host{
        .Workbench = *Workbench,
        .Replays = *Replays,
        .Prompts = prompts,
        .Assets = engine.Content().Assets(),
        .Vocabulary = GameVocabularyOf(module),
        .TickRate = GameConfigurationOf(module).Runtime.FixedTickRate,
        .Folder = RehearsalFolder(project.Directory),
        .OpenGraph = [this](const std::string& asset) { return OpenGraph(asset); },
    });

    DefineActions(catalog);
    DefineEdits(catalog);
    DefineExplorers(catalog);
    Replays->Offer(catalog, ActionHandlers, ExplorerRows);
    Rehearsals->Offer(catalog, ActionHandlers, ExplorerRows);
}

KairoWorkspace::~KairoWorkspace()
{
    Interrupt();
    Problems.Clear(kProblemSource);
}

void KairoWorkspace::DefineActions(ActionCatalog& catalog)
{
    const auto open = [this] { return Workbench->Graph() != nullptr; };
    OfferAction(catalog, ActionHandlers, NewLogicGraphAction(), { .Invoke = [this] {
                    Creation->Clear();
                    Subject = CardSubject::Creating;
                } });
    OfferAction(catalog, ActionHandlers, SaveAction(), { .Invoke = [this] {
                    if (const std::optional<DocumentRef> active = Sheet->ActiveRef())
                        (void)Sources.Save(*active);
                } });
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kClose), .Label = "Close", .Category = "File",
                  .DefaultChords = { { SDLK_W, { .Ctrl = true } } } },
                { .Invoke = [this] { Sheet->CloseActive(); }, .Enabled = open });
    OfferAction(catalog, ActionHandlers, StepBackAction(), { .Invoke = [this] { StepBack(); } });
    OfferAction(catalog, ActionHandlers, FrameAction(), { .Invoke = [this] { Canvas.FrameAll(); }, .Enabled = open });
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kCheck), .Label = "Check Against Current Content", .Category = "Resource" },
                { .Invoke = [this] { Workbench->Refresh(); } });
}

void KairoWorkspace::DefineEdits(ActionCatalog& catalog)
{
    const auto open = [this] { return Workbench->Graph() != nullptr; };
    const auto one = [this] { return Workbench->SelectedElement().has_value(); };
    const auto state = [this] { return Workbench->IsStateSelected(); };
    OfferAction(catalog, ActionHandlers, { .Id = std::string(kAddState), .Label = "Add State", .Category = "Edit" },
                { .Invoke = [this] { Workbench->AddState(); }, .Enabled = open });
    OfferAction(catalog, ActionHandlers, { .Id = std::string(kStartHere), .Label = "Start Here", .Category = "Edit" },
                { .Invoke = [this] { Workbench->StartHere(); }, .Enabled = state });
    OfferAction(catalog, ActionHandlers, { .Id = std::string(kLayOut), .Label = "Lay Out Again", .Category = "Edit" },
                { .Invoke = [this] { Workbench->LayOutAgain(); },
                  .Enabled = [this] { return Workbench->CanLayOutAgain(); } });
    OfferAction(catalog, ActionHandlers, DuplicateAction(),
                { .Invoke = [this] { Workbench->DuplicateSelected(); }, .Enabled = one });
    OfferAction(catalog, ActionHandlers, DeleteAction(),
                { .Invoke = [this] { Workbench->DeleteSelected(); },
                  .Enabled = [this] { return !Workbench->Selected().empty(); } });
}

void KairoWorkspace::DefineExplorers(ActionCatalog& catalog)
{
    ExplorerRows.Offer(catalog, ActionHandlers,
                       { .Id = std::string(kGraphsExplorer), .Title = "Graphs", .Icon = IconId::Folder,
                         .Chords = { { SDLK_A, {} } },
                         .Explore =
                             [this](const ExplorerQuery& query) {
                                 const DataDocument* open = Workbench->Graph();
                                 ExplorerPage page = GraphOutline.Explore(
                                     ProjectFileNodes(Workbench->Graphs(),
                                                     open != nullptr ? open->VirtualPath() : std::string_view{}),
                                     query);
                                 page.Actions = { NewLogicGraphAction().Id, std::string(kCheck) };
                                 page.Empty = "No graph's name holds that.";
                                 return page;
                             },
                         .Choose = [this](std::string_view key, ExplorerChoice,
                                          std::size_t) { (void)OpenGraph(std::string(key)); } });
    ExplorerRows.Offer(catalog, ActionHandlers,
                       { .Id = std::string(kElementsExplorer), .Title = "States and Steps",
                         .Chords = { { SDLK_E, {} } },
                         .Explore =
                             [this](const ExplorerQuery& query) {
                                 const LogicGraphOutline* outline = Workbench->Outline();
                                 ExplorerPage page = ElementOutline.Explore(
                                     outline != nullptr
                                         ? LogicElementNodes(*Workbench->Data(), *outline, Workbench->Selected())
                                         : std::vector<OutlineNode>{},
                                     query);
                                 page.Actions = { std::string(kAddState) };
                                 page.Empty = outline != nullptr ? "Nothing in the graph says that." : "No graph is open.";
                                 return page;
                             },
                         .Choose = [this](std::string_view key, ExplorerChoice choice,
                                          std::size_t) { ChooseElement(key, choice); },
                         // A state is entered by the commit, and left again by picking it.
                         .DoubleClick = ExplorerDoubleClick::EndsInCommit });
    ExplorerRows.Offer(catalog, ActionHandlers,
                       { .Id = std::string(kStepsExplorer), .Title = "Add a Step", .Icon = IconId::Add,
                         .Chords = { { SDLK_O, {} } },
                         .Explore =
                             [this](const ExplorerQuery& query) {
                                 const LogicGraphOutline* outline = Workbench->Outline();
                                 const std::optional<std::size_t> state = Workbench->Inside();
                                 const bool inside = outline != nullptr && state.has_value();
                                 ExplorerPage page = StepOutline.Explore(
                                     inside ? LogicStepNodes(*outline, *state) : std::vector<OutlineNode>{}, query);
                                 page.Empty = inside ? "No kind of step's name holds that."
                                                     : "Open a state first: a step is one of a state's.";
                                 return page;
                             },
                         .Choose = [this](std::string_view key, ExplorerChoice, std::size_t) {
                             if (key.starts_with(kLogicGroupKey))
                             {
                                 StepOutline.Flip(key);
                                 return;
                             }
                             const LogicStepChosen chosen = LogicStepOfNode(key);
                             if (chosen.Held)
                                 Workbench->AddHold(chosen.Choice);
                             else
                                 Workbench->AddStep(chosen.Choice);
                         },
                         .DoubleClick = ExplorerDoubleClick::PicksOnce,
                         .Closed = [this] { Workbench->WantNoStep(); } });
}

void KairoWorkspace::ChooseElement(std::string_view key, ExplorerChoice choice)
{
    if (choice == ExplorerChoice::Reveal)
    {
        ElementOutline.Reveal(std::string(key));
        return;
    }
    if (choice == ExplorerChoice::Open)
    {
        ElementOutline.Flip(key);
        return;
    }
    RevealElement(key);
    if (choice == ExplorerChoice::Commit && Workbench->IsStateSelected())
        Workbench->Enter(Workbench->SelectedElement()->Index);
}

void KairoWorkspace::RevealElement(std::string_view key)
{
    Subject = CardSubject::Graph;
    Revealing = true;
    Workbench->Reveal(key);
}

void KairoWorkspace::StepBack()
{
    const bool held = Canvas.IsHeld();
    Interrupt();
    if (held)
        return;
    if (Subject == CardSubject::Creating)
        Subject = CardSubject::Graph;
    else if (Workbench->Selected().empty() && Workbench->Inside())
        Workbench->Leave();
    else
        Workbench->Select({});
}

void KairoWorkspace::Tick(FrameUpdateContext& ctx)
{
    if (Workbench->Documents.Store().PushWaiting())
        Rehearsals->NoteContentChanged();
    PublishProblems();
    if (Visible)
    {
        Sheet->Update();
        Rehearsals->Advance();
        Replays->Advance(ctx.WallDeltaSeconds);
    }
    ShowMap();
}

void KairoWorkspace::PublishProblems()
{
    std::vector<Problem> problems = Sheet->Problems();
    std::ranges::move(Workbench->Advice(), std::back_inserter(problems));
    Problems.Publish(kProblemSource, std::move(problems));
}

void KairoWorkspace::ShowMap()
{
    if (Surface == nullptr)
        return;
    if (!Visible || !Ground.All.IsValid() || Ground.All.Area() <= 0.0f)
    {
        Surface->Present(std::nullopt);
        return;
    }
    const LogicWorkbench::Shown& map = Workbench->Map();
    const bool elsewhere = Shown.Place != Workbench->Place();
    const bool isAsShown = Shown.Map == map.Revision && Shown.Played == Replays->Revision() && Shown.Ground == Ground
        && Shown.Scale == EditorUi::UiScale;
    if (elsewhere || !isAsShown)
    {
        if (elsewhere)
            Canvas.Cancel();
        BoxMap marked = map.Map;
        Replays->Mark(marked);
        Canvas.Show(marked, Ground, EditorUi::UiScale);
        if (elsewhere)
            Canvas.FrameAll();
        if (Revealing && !Workbench->Selected().empty())
            Canvas.BringIntoView(Workbench->Selected().front());
        Revealing = false;
        Shown = { .Map = map.Revision, .Played = Replays->Revision(), .Place = Workbench->Place(), .Ground = Ground,
                  .Scale = EditorUi::UiScale };
    }
    MapDrawing drawing = Canvas.Draw();
    if (map.Map.Boxes.empty())
        drawing.Note = EmptyNote();
    Surface->Present(drawing);
}

std::string KairoWorkspace::EmptyNote() const
{
    if (Workbench->Graph() == nullptr)
        return "Open a graph (A), or make one (Ctrl+N).";
    return Workbench->Inside() ? "This state has no steps yet: add one (O)." : "This graph has no states yet: add one.";
}

void KairoWorkspace::Interrupt()
{
    Canvas.Cancel();
    Sources.CancelEdits();
}

void KairoWorkspace::SetVisible(bool visible)
{
    Visible = visible;
    if (visible)
        return;
    Interrupt();
    Workbench->WantNoStep();
}

void KairoWorkspace::MoveTo(const WorkspaceWindow& window)
{
    if (Surface != nullptr)
        Surface->MoveTo(window.Content);
}

bool KairoWorkspace::ClaimPlatformEvent(PlatformEventContext& ctx)
{
    return Sheet->ClaimPlatformEvent(ctx.Event);
}

void KairoWorkspace::HandlePlatformEvent(PlatformEventContext& ctx)
{
    if (ctx.Event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
    {
        Interrupt();
        return;
    }
    const std::optional<InputEvent> event = TranslateSdlEvent(ctx.Event);
    if (!event || (ctx.Handled && !Canvas.IsHeld()))
        return;
    const BoxMapPointer::Took took = Canvas.OnInput(*event);
    if (took.Consumed == InputConsumed::Yes)
        ctx.Handled = true;
    if (std::holds_alternative<std::monostate>(took.Asked))
        return;
    Subject = CardSubject::Graph;
    if (Workbench->Take(took.Asked))
        ExplorerRows.Ask(kStepsExplorer);
}

bool KairoWorkspace::OwnsDocument(const DocumentRef& document) const
{
    return Sheet->Owns(document);
}

void KairoWorkspace::RevealDocument(const DocumentRef& document)
{
    ShowDocument(document.Key);
}

WorkspaceDocumentFacet KairoWorkspace::Document() const
{
    WorkspaceDocumentFacet facet;
    Sheet->AppendOpen(facet);
    if (const std::optional<WorkspaceOpenDocument> active = Sheet->ActiveEntry())
    {
        facet.Label = active->Label;
        facet.Changed = active->Changed;
        facet.Active = active->Key;
    }
    return facet;
}

WorkspaceLocationFacet KairoWorkspace::Location() const
{
    const LogicGraphOutline* outline = Workbench->Outline();
    if (outline == nullptr)
        return {};
    WorkspaceLocationFacet facet{ .Parts = {}, .Hierarchy = std::string(kElementsExplorer) };
    const auto add = [&](const LogicGraphElement& element, bool selection) {
        facet.Parts.push_back({ .Label = LogicGraphElementTitle(*Workbench->Data(), element, *outline),
                                .Key = LogicMapKey(*Workbench->Data(), element), .Selection = selection });
    };
    if (const std::optional<std::size_t> state = Workbench->Inside())
        add({ .List = "states", .Index = *state }, false);
    if (const std::optional<LogicGraphElement> selected = Workbench->SelectedElement())
        add(*selected, true);
    return facet;
}

void KairoWorkspace::ShowDocument(std::string_view key)
{
    if (Sheet->Show(key))
        Subject = CardSubject::Graph;
}

bool KairoWorkspace::OpenAsset(const ProjectFile& file)
{
    return OpenGraph(file.AssetPath);
}

bool KairoWorkspace::OpenGraph(const std::string& path)
{
    if (!Sheet->Open(path))
        return false;
    Subject = CardSubject::Graph;
    return true;
}

bool KairoWorkspace::RevealProblem(const Problem& problem)
{
    if (!problem.Document || !OwnsDocument(*problem.Document))
        return false;
    ShowDocument(problem.Document->Key);
    RevealElement(problem.Location);
    return true;
}

std::vector<WorkspaceResourceFacet> KairoWorkspace::Resources()
{
    const DataDocument* open = Workbench->Graph();
    return { { .Role = "Graph", .Primary = true, .Explorer = std::string(kGraphsExplorer),
               .Active = { .Label = open != nullptr ? std::string(PathLeaf(open->VirtualPath())) : std::string{} } } };
}

IWorkspaceTimeline* KairoWorkspace::Timeline()
{
    return Replays.get();
}

WorkspaceSelectionFacet KairoWorkspace::Selection()
{
    WorkspaceSelectionFacet facet = SelectedInGraph();
    if (Subject == CardSubject::Graph && !facet.Title.empty())
    {
        std::vector<PropertySection> running;
        Rehearsals->AppendSections(running);
        Replays->AppendSection(running);
        // A part that is picked comes before what runs. The settings of the graph itself, which are long, come after it.
        const bool isPartPicked = !Workbench->Selected().empty();
        facet.Sections.insert(isPartPicked ? facet.Sections.end() : facet.Sections.begin(), running.begin(), running.end());
    }
    return facet;
}

WorkspaceSelectionFacet KairoWorkspace::SelectedInGraph()
{
    if (Subject == CardSubject::Creating)
        return { .Title = "New Logic Graph", .Sections = { { .Heading = {}, .Source = Creation.get() } } };
    const LogicGraphOutline* outline = Workbench->Outline();
    if (outline == nullptr)
        return {};
    const std::string graph(PathLeaf(Workbench->Graph()->VirtualPath()));
    const std::uint64_t revision = Subjects.Of(std::format("{}#{}", Workbench->Subject(), Workbench->ShownPath()));
    if (const std::size_t count = Workbench->Selected().size(); count > 1)
        return { .Title = std::format("{} selected", count),
                 .Revision = revision,
                 .Subtitle = graph,
                 .Actions = { DeleteAction().Id } };
    if (const std::optional<LogicGraphElement> selected = Workbench->SelectedElement())
    {
        WorkspaceSelectionFacet facet{ .Title = LogicGraphElementTitle(*Workbench->Data(), *selected, *outline),
                                       .Revision = revision,
                                       .Subtitle = graph,
                                       .Actions = { DuplicateAction().Id, DeleteAction().Id },
                                       .Sections = { { .Heading = {}, .Source = PartFields.get() } },
                                       .Focus = Workbench->Focus() };
        if (Workbench->IsStateSelected())
            facet.Actions.insert(facet.Actions.begin(), std::string(kStartHere));
        return facet;
    }
    if (const std::optional<std::size_t> state = Workbench->Inside())
        return { .Title = LogicGraphElementTitle(*Workbench->Data(), { .List = "states", .Index = *state }, *outline),
                 .Revision = revision,
                 .Subtitle = graph,
                 .Actions = { SaveAction().Id, ExplorerTable::ActionOf(kStepsExplorer) },
                 .Sections = { { .Heading = {}, .Source = PartFields.get() } },
                 .Focus = Workbench->Focus() };
    return { .Title = graph,
             .Revision = revision,
             .Actions = { SaveAction().Id, std::string(kAddState), std::string(kClose) },
             .Sections = Sheet->Sections(),
             .Focus = Workbench->Focus() };
}
