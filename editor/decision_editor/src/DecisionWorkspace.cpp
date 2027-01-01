#include "DecisionWorkspace.h"

#include "DecisionExplorers.h"
#include "map/DecisionStateMap.h"

#include "actions/ActionOffer.h"
#include "data/DataDocument.h"
#include "data/DataDocumentOffers.h"
#include "data/DataProperties.h"
#include "documents/DocumentSourceSet.h"
#include "json/JsonObjectEdit.h"
#include "problems/ProblemList.h"
#include "project/Project.h"
#include "text/PathLeaf.h"

#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>

#include <format>
#include <utility>

namespace
{
constexpr std::string_view kProblemSource = "behavior";
constexpr std::string_view kProfilesExplorer = "decision_profiles";
constexpr std::string_view kPartsExplorer = "decision_states";
constexpr std::string_view kPutItHere = "decision.lab.put_here";
constexpr std::string_view kClose = "decision.close";
constexpr std::string_view kCheck = "decision.check";
} // namespace

DecisionWorkspace::DecisionWorkspace(Engine& engine, const ProjectDescriptor& project, ProjectVocabulary& vocabulary,
                                     DocumentSourceSet& sources, DataDocumentStore& store, ProjectFileSteps* files,
                                     PromptQueue& prompts, ActionCatalog& catalog, ProblemList& problems,
                                     const DataSubtypeAuthoringSetup& authorings)
    : Workbench(engine.Content().Assets(), store, vocabulary, project.ContentFolders())
    , Sheet(Workbench.Documents, prompts, authorings, files)
    , PartFields(Sheet.FieldsWithin([this] { return Workbench.Profile(); }, [this] { return Workbench.ShownPath(); }))
    , Lab(engine.Content().Assets(), vocabulary)
    , Pane(engine.TryUi())
    , Sources(sources)
    , Problems(problems)
{
    DefineActions(catalog);
    DefineExplorers(catalog);
}

DecisionWorkspace::~DecisionWorkspace()
{
    Interrupt();
    Problems.Clear(kProblemSource);
}

void DecisionWorkspace::DefineActions(ActionCatalog& catalog)
{
    const auto open = [this] { return Workbench.Profile() != nullptr; };
    OfferSave(catalog, ActionHandlers, Sheet, Sources);
    OfferClose(catalog, ActionHandlers, Sheet, std::string(kClose));
    OfferAction(catalog, ActionHandlers, StepBackAction(), { .Invoke = [this] {
                    const bool held = Pane.IsHeld();
                    Interrupt();
                    if (!held)
                        Workbench.Select({});
                } });
    OfferAction(catalog, ActionHandlers, FrameAction(), { .Invoke = [this] { Pane.FrameAll(); }, .Enabled = open });
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kCheck), .Label = "Check Against Current Content", .Category = "Resource" },
                { .Invoke = [this] { Workbench.Refresh(); } });
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kPutItHere), .Label = "What If It Is Here", .Category = "Edit" },
                { .Invoke = [this] { Lab.PutIn(Workbench.SelectedState()); },
                  .Enabled = [this] { return !Workbench.SelectedState().empty(); } });
}

void DecisionWorkspace::DefineExplorers(ActionCatalog& catalog)
{
    ExplorerRows.Offer(catalog, ActionHandlers,
                       DataFileExplorer({ .Id = std::string(kProfilesExplorer), .Title = "Behaviors",
                                          .Files = [this] { return std::span<const ProjectFile>(Workbench.Profiles()); },
                                          .InHand = [this] { return Workbench.Profile(); },
                                          .Actions = { std::string(kCheck) },
                                          .Empty = "No behavior's name holds that.",
                                          .Choose = [this](std::string_view path) { (void)Sheet.Open(path); } }));
    ExplorerRows.Offer(catalog, ActionHandlers,
                       { .Id = std::string(kPartsExplorer), .Title = "States",
                         .Chords = { { SDLK_E, {} } },
                         .Explore =
                             [this](const ExplorerQuery& query) {
                                 const JsonValue* data = Workbench.Data();
                                 ExplorerPage page = PartOutline.Explore(
                                     data != nullptr ? DecisionPartNodes(*data, Workbench.Selected())
                                                     : std::vector<OutlineNode>{},
                                     query);
                                 page.Empty = data != nullptr ? "No state's name holds that." : "No behavior is open.";
                                 return page;
                             },
                         .Choose = [this](std::string_view key, ExplorerChoice choice, std::size_t) {
                             if (choice == ExplorerChoice::Reveal)
                                 PartOutline.Reveal(std::string(key));
                             else if (choice == ExplorerChoice::Open)
                                 PartOutline.Flip(key);
                             else
                                 RevealPart(key);
                         } });
}

void DecisionWorkspace::RevealPart(std::string_view path)
{
    Workbench.Reveal(path);
    if (!Workbench.Selected().empty())
        Pane.BringIntoView(Workbench.Selected().front());
}

void DecisionWorkspace::Tick(FrameUpdateContext&)
{
    (void)Workbench.Documents.Store().PushWaiting();
    Lab.Update(Workbench.Profile(), Workbench.Documents.Store(), Visible);
    PublishProblems();
    if (Visible)
        Sheet.Update();
    ShowMap();
}

void DecisionWorkspace::PublishProblems()
{
    std::vector<Problem> problems = Sheet.Problems();
    for (const std::string& advice : Lab.Advice())
        problems.push_back({ .Severity = ProblemSeverity::Info, .Message = advice,
                             .Document = Sheet.ActiveRef() });
    Problems.Publish(kProblemSource, std::move(problems));
}

void DecisionWorkspace::ShowMap()
{
    if (!Visible)
    {
        Pane.Hide();
        return;
    }
    const std::uint64_t place = Workbench.Place();
    const DecisionWorkbench::Shown& map = Workbench.Map();
    Pane.Show({ .Place = place, .Map = map.Revision, .Marks = Lab.Revision() },
              [&] {
                  BoxMap marked = map.Map;
                  if (Lab.Moment())
                      MarkDecisionMoment(marked, *Lab.Moment());
                  return marked;
              },
              [this] { return EmptyNote(); });
}

std::string DecisionWorkspace::EmptyNote() const
{
    const JsonValue* data = Workbench.Data();
    if (data == nullptr)
        return "Open a behavior (A).";
    return FindMember(*data, "states") != nullptr
             ? "This one has no states yet."
             : "This one has no states: it always chooses from one list of tactics.";
}

void DecisionWorkspace::Interrupt()
{
    Pane.Cancel();
    Sources.CancelEdits();
}

void DecisionWorkspace::SetVisible(bool visible)
{
    Visible = visible;
    if (!visible)
        Interrupt();
}

bool DecisionWorkspace::ClaimPlatformEvent(PlatformEventContext& ctx)
{
    return Sheet.ClaimPlatformEvent(ctx.Event);
}

void DecisionWorkspace::HandlePlatformEvent(PlatformEventContext& ctx)
{
    if (ctx.Event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
    {
        Interrupt();
        return;
    }
    if (std::string ledTo = Workbench.Take(Pane.OnPlatformEvent(ctx)); !ledTo.empty())
        Pane.BringIntoView(std::move(ledTo));
}

WorkspaceLocationFacet DecisionWorkspace::Location() const
{
    const std::optional<DecisionPart> selected = Workbench.SelectedPart();
    if (!selected)
        return {};
    WorkspaceLocationFacet facet{ .Parts = {}, .Hierarchy = std::string(kPartsExplorer) };
    const auto add = [&](const DecisionPart& part, bool selection) {
        facet.Parts.push_back({ .Label = DecisionPartTitle(*Workbench.Data(), part), .Key = DecisionPartPath(part),
                                .Selection = selection });
    };
    if (selected->Exit)
        add({ .State = selected->State, .Exit = std::nullopt }, false);
    add(*selected, true);
    return facet;
}

bool DecisionWorkspace::RevealProblem(const Problem& problem)
{
    if (!problem.Document || !OwnsDocument(*problem.Document))
        return false;
    ShowDocument(problem.Document->Key);
    RevealPart(problem.Location);
    return true;
}

std::vector<WorkspaceResourceFacet> DecisionWorkspace::Resources()
{
    return { DataFileInHand("Behavior", kProfilesExplorer, Workbench.Profile()) };
}

WorkspaceSelectionFacet DecisionWorkspace::Selection()
{
    const DataDocument* profile = Workbench.Profile();
    if (profile == nullptr)
        return {};
    const std::string name(PathLeaf(profile->VirtualPath()));
    const std::string path = Workbench.ShownPath();
    const std::uint64_t revision =
        Subjects.Of(std::format("{}#{}#{}", profile->VirtualPath(), path, Workbench.Selected().size()));
    if (const std::size_t count = Workbench.Selected().size(); count > 1)
        return { .Title = std::format("{} selected", count), .Revision = revision, .Subtitle = name };
    std::vector<PropertySection> lab = Lab.Sections();
    if (const std::optional<DecisionPart> selected = Workbench.SelectedPart())
    {
        WorkspaceSelectionFacet facet{ .Title = DecisionPartTitle(*Workbench.Data(), *selected),
                                       .Revision = revision,
                                       .Subtitle = name,
                                       .Sections = { { .Heading = {}, .Source = PartFields.get() } },
                                       .Focus = Workbench.Focus() };
        if (!Workbench.SelectedState().empty())
            facet.Actions.push_back(std::string(kPutItHere));
        facet.Sections.insert(facet.Sections.end(), lab.begin(), lab.end());
        return facet;
    }
    // Its own settings are long, so what it does comes before them.
    const std::vector<PropertySection> fields = Sheet.Sections();
    lab.insert(lab.end(), fields.begin(), fields.end());
    return { .Title = name,
             .Revision = revision,
             .Actions = { SaveAction().Id, std::string(kClose) },
             .Sections = std::move(lab),
             .Focus = Workbench.Focus() };
}
