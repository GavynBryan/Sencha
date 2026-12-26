#include "AnimationWorkspace.h"

#include "AnimationLenses.h"
#include "AnimationStage.h"
#include "authoring/AnimationBoneProperties.h"
#include "authoring/AnimationExplorers.h"
#include "authoring/AnimationLabProperties.h"
#include "authoring/AnimationMigrationProperties.h"
#include "authoring/AnimationPreviewStatus.h"
#include "authoring/AnimationPreviewWorkspace.h"
#include "authoring/AnimationRigCreation.h"
#include "authoring/AnimationRigDocumentEdits.h"
#include "authoring/AnimationRigProblems.h"
#include "authoring/AnimationRigReportProperties.h"
#include "authoring/AnimationScenarioBatchProperties.h"
#include "authoring/AnimationStageProperties.h"
#include "authoring/AnimationTimeline.h"
#include "authoring/AnimationTimelineLanes.h"
#include "authoring/AnimationTraceProperties.h"
#include "problems/ProblemList.h"
#include "project/ProjectFiles.h"
#include "text/PathLeaf.h"

#include "actions/ActionOffer.h"
#include "data/DataCreation.h"
#include "data/DataDocumentSheet.h"
#include "data/DataDocumentStore.h"
#include "documents/DocumentSourceSet.h"
#include "project/Project.h"
#include "prompts/DocumentPrompts.h"
#include "workspaces/WorkspaceWindow.h"

#include <anim/AnimationClip.h>
#include <anim/Skeleton.h>
#include <app/Engine.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <core/console/ConsoleTypes.h>
#include <ui/UiService.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <format>
#include <initializer_list>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace
{
constexpr std::string_view kCommandOwner = "editor.animation";
constexpr std::string_view kProblemSource = "animation";
constexpr std::string_view kDeclareAction = "animation.declare_names";
} // namespace

ActionDefinition NewRigAction()
{
    return { .Id = "animation.rig.new", .Label = "New Rig", .Category = "Resource" };
}

AnimationWorkspace::AnimationWorkspace(Engine& engine, const ProjectDescriptor& project, Game* module,
                                       DocumentSourceSet& sources, DataDocumentStore& store, ProjectFileSteps* files,
                                       PromptQueue& prompts, ActionCatalog& catalog, ProblemList& problems,
                                       const DataSubtypeAuthoringSetup& authorings)
    : EngineRef(engine)
    , Sources(sources)
    , Store(store)
    , Problems(problems)
    , Prompts(prompts.MakeAsker())
{
    std::function<void(World&)> vocabulary;
    if (module != nullptr)
        vocabulary = [module](World& world) { module->OnRegisterVocabulary(world); };
    const std::filesystem::path authoringRoot =
        project.ContentRoots.empty() ? std::filesystem::path{} : std::filesystem::path(project.ContentRoots.front());
    Workspace = std::make_unique<AnimationPreviewWorkspace>(engine.Content().Assets(), sources, store,
                                                            std::move(vocabulary), authoringRoot);
    const auto openDocument = [this](const std::string& path) { (void)OpenDocument(path); };
    const auto openRig = [this](const std::string& path) { OpenRig(path); };
    Bone = std::make_unique<AnimationBoneProperties>(*Workspace);
    RigReport = std::make_unique<AnimationRigReportProperties>(*Workspace);
    Batch = std::make_unique<AnimationScenarioBatchProperties>(*Workspace, openRig);
    Migration = std::make_unique<AnimationMigrationProperties>(*Workspace);
    Trace = std::make_unique<AnimationTraceProperties>(openRig);
    LabSheet = std::make_unique<AnimationLabProperties>(*Workspace);
    Clock = std::make_unique<AnimationTimeline>(*Workspace);
    Audition = std::make_unique<AnimationAuditionProperties>(*Workspace);
    Scenario = std::make_unique<AnimationScenarioProperties>(*Workspace);
    Creation = std::make_unique<AnimationRigCreation>(*Workspace, [this] { ShowCard(CardSubject::Stage); });
    Sheet = std::make_unique<DataDocumentSheet>(Workspace->Documents, prompts, authorings, files);
    NewDocument = std::make_unique<DataCreation>(
        [this] { return Workspace->Documents.CreatableSubtypes(); },
        [this](const std::string& subtype, const std::string& path, std::string& error) {
            if (Workspace->Documents.Create(subtype, path, error) == nullptr)
                return false;
            Workspace->RefreshBrowser();
            ShowCard(CardSubject::Document);
            return true;
        });

    Lenses = std::make_unique<AnimationLenses>(*Workspace, engine.Content().Assets(), engine.TryUi(), files, openDocument);
    Stage = std::make_unique<AnimationStage>(engine, *Workspace);
    Stage->Use(Lenses->ShownView().Tool);

    DefineActions(catalog);
    DefineDocumentActions(catalog);
    DefineExplorers(catalog);
    DefineTransport(catalog);
    DefineNameDeclaration(catalog);
    DefineLenses(catalog);
    DefineRuns(catalog);
    RegisterCommands();
}

AnimationWorkspace::~AnimationWorkspace()
{
    EngineRef.Console().Registry().UnregisterOwner(kCommandOwner);
    Workspace->Sources.CancelEdits();
    Stage.reset();
    Lenses.reset();
    NewDocument.reset();
    Sheet.reset();
    Creation.reset();
    Scenario.reset();
    Audition.reset();
    Problems.Clear(kProblemSource);
    LabSheet.reset();
    Trace.reset();
    Migration.reset();
    Batch.reset();
    RigReport.reset();
    Bone.reset();
    Clock.reset();
    Workspace.reset();
}

void AnimationWorkspace::RegisterCommands()
{
    EngineRef.Console().Registry().RegisterCommand({
        .Name = "animation.audition",
        .Owner = std::string(kCommandOwner),
        .Usage = "animation.audition <mesh> [clip]",
        .Help = "Audition a skinned mesh, and optionally one of its clips, in the animation workspace.",
        .Callback = [this](ConsoleExecutionContext&, std::span<const std::string> args) {
            ConsoleResult result;
            if (args.empty() || args.size() > 2)
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("expected <mesh> [clip]");
                return result;
            }
            if (!Workspace->Audition.SelectMesh(args[0]) || (args.size() == 2 && !Workspace->AuditionClip(args[1])))
            {
                result.Status = ConsoleStatus::ExecutionFailed;
                result.Error(Workspace->Audition.Error);
                return result;
            }
            result.Info("auditioning '" + args[0] + "'");
            return result;
        },
    });
}

void AnimationWorkspace::DefineActions(ActionCatalog& catalog)
{
    OfferAction(catalog, ActionHandlers, FrameAction(), { .Invoke = [this] { Stage->Frame(); } });
    OfferAction(catalog, ActionHandlers, StepBackAction(), { .Invoke = [this] {
                    const bool dragging = Stage->CancelDrag();
                    Workspace->Sources.CancelEdits();
                    AnimationNavigation& navigation = Workspace->Rig.Navigation;
                    if (dragging)
                        return;
                    if (navigation.Joint >= 0)
                        navigation.Joint = -1;
                    else if (const AnimationLenses::View& lens = Lenses->ShownView();
                             Subject == CardSubject::Lens && lens.StepBack && lens.StepBack())
                        return;
                    else
                        ShowCard(CardSubject::Stage);
                } });
    OfferAction(catalog, ActionHandlers,
                { .Id = "animation.bind_pose", .Label = "Bind Pose", .Category = "Explore" },
                { .Invoke = [this] { (void)Workspace->AuditionClip({}); } });
    OfferAction(catalog, ActionHandlers,
                { .Id = "animation.neutral_material", .Label = "Neutral Material", .Category = "Explore" },
                { .Invoke = [this] { (void)Workspace->Audition.SelectMaterial({}); } });
    OfferAction(catalog, ActionHandlers,
                { .Id = "animation.refresh", .Label = "Refresh Content", .Category = "Explore", .Icon = IconId::Refresh },
                { .Invoke = [this] { Workspace->RefreshBrowser(); } });
    OfferAction(catalog, ActionHandlers, NewRigAction(), { .Invoke = [this] { ShowCard(CardSubject::NewRig); } });
    OfferAction(catalog, ActionHandlers, { .Id = "animation.view.joints", .Label = "Joints", .Category = "View" },
                { .Invoke = [this] { Stage->ShowJoints = !Stage->ShowJoints; },
                  .Checked = [this] { return Stage->ShowJoints; } });
    OfferAction(catalog, ActionHandlers, { .Id = "animation.view.path", .Label = "Path", .Category = "View" },
                { .Invoke = [this] { Stage->ShowPath = !Stage->ShowPath; },
                  .Enabled = [this] { return Workspace->Rig.Simulation.SubjectTransform() != nullptr; },
                  .Checked = [this] { return Stage->ShowPath; } });
    OfferAction(catalog, ActionHandlers,
                { .Id = "timeline.source.audition", .Label = "Audition Clock", .Category = "View" },
                { .Invoke = [this] {
                      Lenses->Events().CancelMove();
                      Workspace->Viewport.Source = AnimationViewportSource::Audition;
                  },
                  .Checked = [this] { return Workspace->Viewport.Source == AnimationViewportSource::Audition; } });
    OfferAction(catalog, ActionHandlers,
                { .Id = "timeline.source.simulation", .Label = "Simulation Clock", .Category = "View" },
                { .Invoke = [this] {
                      Lenses->Events().CancelMove();
                      Workspace->Viewport.Source = AnimationViewportSource::Simulation;
                  },
                  .Enabled = [this] { return Workspace->Rig.Simulation.IsOpen(); },
                  .Checked = [this] { return Workspace->Viewport.Source == AnimationViewportSource::Simulation; } });
}

void AnimationWorkspace::DefineDocumentActions(ActionCatalog& catalog)
{
    OfferAction(catalog, ActionHandlers, SaveAction(), { .Invoke = [this] {
                    for (const DocumentRef& document : EditedDocuments())
                        (void)Sources.Save(document);
                } });
    OfferAction(catalog, ActionHandlers,
                { .Id = "animation.document.new", .Label = "New Animation Document", .Category = "File",
                  .DefaultChords = { { SDLK_N, { .Ctrl = true } } } },
                { .Invoke = [this] {
                    NewDocument->Clear();
                    ShowCard(CardSubject::NewDocument);
                } });
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kCloseAnimationDocument), .Label = "Close Document", .Category = "File",
                  .DefaultChords = { { SDLK_W, { .Ctrl = true } } } },
                { .Invoke = [this] { CloseEditedDocument(); },
                  .Enabled = [this] { return CanClose(); } });
    const auto rigOpen = [this] { return Workspace->Rig.Simulation.IsOpen() && Workspace->Rig.Scenario.IsOpen(); };
    OfferAction(catalog, ActionHandlers,
                { .Id = "animation.scenario.save", .Label = "Save Scenario", .Category = "Resource" },
                { .Invoke = [this] { (void)Sources.Save(Workspace->Rig.Scenario.Ref()); }, .Enabled = rigOpen });
    OfferAction(catalog, ActionHandlers,
                { .Id = "animation.scenario.revert", .Label = "Revert Scenario", .Category = "Resource" },
                { .Invoke = [this] { (void)Workspace->RevertScenario(); },
                  .Enabled = [this, rigOpen] { return rigOpen() && Workspace->Rig.Scenario.IsChanged(); } });
}

void AnimationWorkspace::DefineExplorers(ActionCatalog& catalog)
{
    // A group opens or closes rather than being chosen.
    const auto flipped = [](TreeOutline& outline, std::string_view key) {
        const std::optional<AnimationExplorerItem> item = ParseAnimationExplorerKey(key);
        if (!item || item->What != AnimationExplorerItem::Kind::Group)
            return false;
        outline.Flip(key);
        return true;
    };
    ExplorerRows.Offer(
        catalog, ActionHandlers,
        { .Id = "anim_content", .Title = "Content", .Icon = IconId::Folder, .Chords = { { SDLK_C, {} } },
          .Explore =
              [this](const ExplorerQuery& query) {
                  ExplorerPage page = ContentOutline.Explore(AnimationContentNodes(*Workspace), query);
                  page.Actions = { "animation.bind_pose", "animation.neutral_material", "animation.refresh" };
                  page.Empty = "No meshes, skeletons, clips or materials hold that.";
                  return page;
              },
          .Choose =
              [this, flipped](std::string_view key, ExplorerChoice, std::size_t) {
                  if (flipped(ContentOutline, key))
                      return;
                  const std::optional<AnimationExplorerItem> item = ParseAnimationExplorerKey(key);
                  if (!item)
                      return;
                  AnimationAuditionSelection& audition = Workspace->Audition;
                  using Kind = AnimationExplorerItem::Kind;
                  if (item->What == Kind::Mesh)
                      (void)audition.SelectMesh(item->Path);
                  else if (item->What == Kind::Skeleton)
                      (void)audition.SelectSkeleton(item->Path);
                  else if (item->What == Kind::Clip)
                      (void)Workspace->AuditionClip(item->Path);
                  else if (item->What == Kind::Material)
                      (void)audition.SelectMaterial(item->Path);
              } });
    ExplorerRows.Offer(catalog, ActionHandlers,
                       { .Id = "anim_rigs", .Title = "Rigs", .Icon = IconId::Folder, .Chords = { { SDLK_R, {} } },
                         .Explore =
                             [this](const ExplorerQuery& query) {
                                 ExplorerPage page = RigOutline.Explore(AnimationRigNodes(*Workspace), query);
                                 page.Actions = { NewRigAction().Id };
                                 page.Empty = "No rig or animation document holds that.";
                                 return page;
                             },
                         .Choose =
                             [this, flipped](std::string_view key, ExplorerChoice, std::size_t) {
                                 if (flipped(RigOutline, key))
                                     return;
                                 const std::optional<AnimationExplorerItem> item = ParseAnimationExplorerKey(key);
                                 if (item && item->What == AnimationExplorerItem::Kind::Rig)
                                     OpenRig(item->Path);
                                 else if (item && item->What == AnimationExplorerItem::Kind::Document)
                                     (void)OpenDocument(item->Path);
                             } });
    ExplorerRows.Offer(
        catalog, ActionHandlers,
        { .Id = "anim_skeleton", .Title = "Skeleton", .Chords = { { SDLK_J, {} } },
          .Explore =
              [this](const ExplorerQuery& query) {
                  const SkeletonData& skeleton = Workspace->Audition.Session.Skeleton();
                  ExplorerPage page = SkeletonOutline.Explore(
                      AnimationSkeletonNodes(skeleton, Workspace->Rig.Navigation.Joint), query);
                  page.Empty = skeleton.Joints.empty() ? "Nothing with a skeleton is auditioned."
                                                       : "No joint's name holds that.";
                  return page;
              },
          .Choose =
              [this](std::string_view key, ExplorerChoice choice, std::size_t) {
                  const std::optional<AnimationExplorerItem> item = ParseAnimationExplorerKey(key);
                  if (!item)
                      return;
                  if (item->What == AnimationExplorerItem::Kind::Group || choice == ExplorerChoice::Open)
                      SkeletonOutline.Flip(key);
                  else if (item->What == AnimationExplorerItem::Kind::Joint)
                      Workspace->Rig.Navigation.Joint = item->Joint;
              } });
}

void AnimationWorkspace::DefineTransport(ActionCatalog& catalog)
{
    const auto offer = [&](std::string id, std::string label, std::vector<KeyChord> chords, ActionBinding handler) {
        handler.Enabled = [this, enabled = std::move(handler.Enabled)] {
            return !Clock->IsLab() && (!enabled || enabled());
        };
        OfferAction(catalog, ActionHandlers,
                    { .Id = std::move(id), .Label = std::move(label), .Category = "Timeline",
                      .DefaultChords = std::move(chords) },
                    std::move(handler));
    };
    offer("timeline.play", "Play", { { SDLK_SPACE, {} } },
          { .Invoke = [this] { Clock->TogglePlay(); }, .Checked = [this] { return Clock->IsPlaying(); } });
    offer("timeline.restart", "Restart", { { SDLK_HOME, {} } }, { .Invoke = [this] { Clock->Restart(); } });
    offer("timeline.step_back", "Step Back", { { SDLK_COMMA, {} } }, { .Invoke = [this] { Clock->Step(-1); } });
    offer("timeline.step_forward", "Step Forward", { { SDLK_PERIOD, {} } }, { .Invoke = [this] { Clock->Step(1); } });
    offer("timeline.loop", "Loop", { { SDLK_L, {} } },
          { .Invoke = [this] { Workspace->Audition.Session.SetLoop(!Workspace->Audition.Session.IsLooping()); },
            .Enabled = [this] { return !Clock->IsSimulation(); },
            .Checked = [this] { return !Clock->IsSimulation() && Workspace->Audition.Session.IsLooping(); } });
    offer("timeline.slower", "Slower", { { SDLK_LEFTBRACKET, {} } }, { .Invoke = [this] { Clock->ChangeSpeed(-1); } });
    offer("timeline.faster", "Faster", { { SDLK_RIGHTBRACKET, {} } }, { .Invoke = [this] { Clock->ChangeSpeed(1); } });
    offer("timeline.run_ahead", "Run a Second Ahead", { { SDLK_PERIOD, { .Shift = true } } },
          { .Invoke = [this] { Clock->RunAhead(); }, .Enabled = [this] { return Clock->IsSimulation(); } });
    offer("timeline.live", "Back to Live", { { SDLK_END, {} } },
          { .Invoke = [this] { Clock->ReturnToLive(); }, .Checked = [this] { return Clock->IsLive(); } });
}

void AnimationWorkspace::PublishProblems()
{
    std::vector<AnimDiagnostic> diagnostics = Workspace->Rig.Simulation.Problems();
    diagnostics.insert(diagnostics.end(), Workspace->Rig.LoadProblems.begin(), Workspace->Rig.LoadProblems.end());
    // A working document the preview refused runs on its last valid version.
    std::vector<Problem> kept = Sheet->Problems();
    for (const DataDocument* document : Workspace->Documents.Documents())
        if (const DataResidentState* state = Workspace->Documents.Store().ResidentStateOf(*document);
            state != nullptr && state->Status == DataResidentStatus::KeptLastValid)
            kept.push_back({ .Severity = ProblemSeverity::Warning,
                             .Message = std::format("{}: {}", PathLeaf(document->VirtualPath()),
                                                    AnimationPreviewStatusText(state)),
                             .Document = Workspace->Documents.RefOf(*document) });
    for (const std::string* error : std::initializer_list<const std::string*>{
             &Stage->Problem(), &DeclareError, &Workspace->DocumentError, &Workspace->Rig.Error })
        if (!error->empty())
            kept.push_back({ .Severity = ProblemSeverity::Error, .Message = *error });
    std::string signature;
    for (const Problem& problem : kept)
        signature += problem.Message + problem.Location + "\n";
    for (const AnimDiagnostic& diagnostic : diagnostics)
        signature += diagnostic.AssetPath + diagnostic.FieldPath + diagnostic.Code + diagnostic.Message + "\n";
    if (signature == ProblemSignature)
        return;
    ProblemSignature = std::move(signature);
    // Reads documents, so only when the problems change.
    Undeclared = UndeclaredAnimationNamesOf(Workspace->Rig.Simulation, Workspace->Documents);

    std::vector<Problem> problems = AnimationRigProblems(diagnostics, Undeclared, Workspace->Documents.Store());
    problems.insert(problems.end(), std::make_move_iterator(kept.begin()), std::make_move_iterator(kept.end()));
    Problems.Publish(kProblemSource, std::move(problems));
}

bool AnimationWorkspace::RevealProblem(const Problem& problem)
{
    if (problem.Location == kUndeclaredAnimationNames)
    {
        ShowCard(CardSubject::Stage);
        return true;
    }
    if (!problem.Document || problem.Document->Source != &Workspace->Documents.Store()
        || !OpenDocument(problem.Document->Key))
        return false;
    Sheet->Reveal(problem.Document->Key, problem.Location);
    return true;
}

void AnimationWorkspace::DefineRuns(ActionCatalog& catalog)
{
    Runs = {
        { .Kind = RunKind::Lab, .Action = "animation.run.lab", .Label = "Session Lab", .Title = "Session lab",
          .Source = LabSheet.get() },
        { .Kind = RunKind::Batch, .Action = "animation.run.batch", .Label = "Scenario Batch",
          .Title = "Scenario batch", .Source = Batch.get() },
        { .Kind = RunKind::Migration, .Action = "animation.run.migration", .Label = "Clip Player Migration",
          .Title = "Clip player migration", .Source = Migration.get(),
          .Opened = [this] { Migration->ScanOnce(); } },
        { .Kind = RunKind::Trace, .Action = "animation.run.trace", .Label = "Imported Trace",
          .Title = "Imported trace", .Source = Trace.get() },
    };
    for (const RunView& run : Runs)
        OfferAction(catalog, ActionHandlers,
                    { .Id = std::string(run.Action), .Label = std::string(run.Label), .Category = "Run" },
                    { .Invoke = [this, kind = run.Kind] { ShowRun(kind); } });
}

const AnimationWorkspace::RunView& AnimationWorkspace::RunOf(RunKind kind) const
{
    return *std::ranges::find(Runs, kind, &RunView::Kind);
}

void AnimationWorkspace::ShowRun(RunKind kind)
{
    ShownRun = kind;
    if (const RunView& run = RunOf(kind); run.Opened)
        run.Opened();
    ShowCard(CardSubject::Run);
}

void AnimationWorkspace::DefineNameDeclaration(ActionCatalog& catalog)
{
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kDeclareAction), .Label = "Declare Names Beside the Rig", .Category = "Resource" },
                { .Invoke = [this] {
                      DeclareError.clear();
                      (void)DeclareUndeclaredAnimationNames(Workspace->Documents, Workspace->Rig.Simulation,
                                                            Workspace->Rig.Path, DeclareError);
                      ProblemSignature.clear();
                  },
                  .Enabled = [this] { return !Undeclared.empty(); } });
}

void AnimationWorkspace::DefineLenses(ActionCatalog& catalog)
{
    Lenses->Offer(catalog, ActionHandlers, [this](AnimationLens lens) { ShowLens(lens); });
    OfferAction(catalog, ActionHandlers,
                { .Id = "animation.event.add", .Label = "Add Event at Playhead", .Category = "Edit",
                  .DefaultChords = { { SDLK_E, {} } } },
                { .Invoke = [this] {
                      Lenses->Events().AddAtPlayhead();
                      ShowLens(AnimationLens::Events);
                  },
                  .Enabled = [this] { return !Clock->IsSimulation() && Lenses->Events().Events() != nullptr; } });
    const auto canDelete = [this] {
        const AnimationLenses::View& lens = Lenses->ShownView();
        return Subject == CardSubject::Lens && lens.CanDelete && lens.CanDelete();
    };
    OfferAction(catalog, ActionHandlers, DeleteAction(),
                { .Invoke = [this, canDelete] {
                      if (canDelete())
                          Lenses->ShownView().Delete();
                  },
                  .Enabled = canDelete });
}

WorkspaceOperationFacet AnimationWorkspace::Operation()
{
    return Lenses->Operation();
}

WorkspaceTimelineFacet AnimationWorkspace::Facet()
{
    WorkspaceTimelineFacet facet = Clock->Facet();
    if (Clock->IsLab())
        return facet;
    const AnimationLenses::View& lens = Lenses->ShownView();
    if (lens.Lanes && Clock->IsSimulation())
        lens.Lanes(facet.Lanes);
    if (lens.Marks && !Clock->IsSimulation() && facet.End > 0.0)
        facet.Marks = lens.Marks(facet.End);
    return facet;
}

void AnimationWorkspace::Pick(std::string_view key)
{
    if (const std::optional<AnimationLanePick> pick = ParseAnimationLaneKey(key))
    {
        if (!pick->Lens)
        {
            Clock->InspectLabTick(static_cast<AnimTick>(std::max(pick->Index, 0)));
            return;
        }
        Lenses->Pick(*pick);
        ShowLens(*pick->Lens);
        return;
    }
    if (const std::optional<std::uint32_t> event = ParseAnimationEventMarkKey(key))
    {
        Lenses->Events().Pick(*event);
        ShowLens(AnimationLens::Events);
    }
}

void AnimationWorkspace::MoveMark(std::string_view key, double time, TimelineDrag drag)
{
    const std::optional<std::uint32_t> event = ParseAnimationEventMarkKey(key);
    if (!event)
        return;
    if (drag == TimelineDrag::Begin)
    {
        Workspace->Sources.CancelEdits();
        Pick(key);
    }
    Lenses->Events().MoveMark(*event, time, drag);
}

void AnimationWorkspace::Scrub(double time, TimelineDrag)
{
    Clock->Scrub(time);
}

void AnimationWorkspace::Tick(FrameUpdateContext& ctx)
{
    // The preview runs only while it can be seen; a background tab keeps its
    // place and resumes where it stopped.
    if (!Visible)
        return;
    Lenses->Events().FollowClip();
    PublishProblems();
    if (Subject == CardSubject::Document)
        Sheet->Update();
    Workspace->Advance(ctx.WallDeltaSeconds);
    Workspace->ExtractViewport();
    Stage->Show(ContentRect, ClearRect);
}

void AnimationWorkspace::Interrupt()
{
    Workspace->Audition.Session.Pause();
    Stage->Interrupt();
    Workspace->Sources.CancelEdits();
}

void AnimationWorkspace::SetVisible(bool visible)
{
    Visible = visible;
    Stage->SetShown(visible);
    if (!visible)
        Interrupt();
}

void AnimationWorkspace::MoveTo(const WorkspaceWindow& window)
{
    Stage->MoveTo(window.Content);
    Lenses->MoveTo(window.Content);
}

bool AnimationWorkspace::ClaimPlatformEvent(PlatformEventContext& ctx)
{
    return Subject == CardSubject::Document && Sheet->ClaimPlatformEvent(ctx.Event);
}

void AnimationWorkspace::HandlePlatformEvent(PlatformEventContext& ctx)
{
    if (ctx.Event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
        Interrupt();
    else
        Stage->HandlePlatformEvent(ctx);
}

std::vector<DocumentRef> AnimationWorkspace::EditedDocuments() const
{
    if (Subject == CardSubject::Lens)
        if (const AnimationLenses::View& lens = Lenses->ShownView(); lens.Documents)
            return lens.Documents();
    if (const std::optional<DocumentRef> sheet = Sheet->ActiveRef(); Subject == CardSubject::Document && sheet)
        return { *sheet };
    if (Subject == CardSubject::Stage && Workspace->Rig.Scenario.IsOpen())
        return { Workspace->Rig.Scenario.Ref() };
    return {};
}

bool AnimationWorkspace::OwnsDocument(const DocumentRef& document) const
{
    return document.Source == &Workspace->ClipEvents || document.Source == &Workspace->Rig.Scenario
        || Sheet->Owns(document);
}

void AnimationWorkspace::RevealDocument(const DocumentRef& document)
{
    // An undo of what the Body lens did is seen on it, not on the sheet of the file it wrote.
    const bool onLens = Subject == CardSubject::Lens && Lenses->Shown() == AnimationLens::Body;
    const bool onSheet = Subject == CardSubject::Document && Sheet->ActiveRef() == document;
    if ((Lenses->ShowsOnBody(document) && !onSheet) || (onLens && document.Key == Workspace->Rig.Path))
        ShowLens(AnimationLens::Body);
    else
        ShowDocument(Workspace->DialKeyOf(document));
}

WorkspaceDocumentFacet AnimationWorkspace::Document() const
{
    WorkspaceDocumentFacet facet;
    Workspace->AppendDialDocuments(facet);
    Sheet->AppendOpen(facet);
    if (const std::vector<DocumentRef> edited = EditedDocuments(); !edited.empty())
    {
        const std::string key = Workspace->DialKeyOf(edited.front());
        if (const auto open = std::ranges::find(facet.Open, key, &WorkspaceOpenDocument::Key); open != facet.Open.end())
        {
            facet.Label = open->Label;
            facet.Changed = open->Changed;
            facet.Active = key;
        }
    }
    return facet;
}

void AnimationWorkspace::ShowDocument(std::string_view key)
{
    if (key.starts_with(kEventsDialKey))
    {
        const std::string clip(key.substr(kEventsDialKey.size()));
        if (Workspace->Audition.ClipPath != clip)
            (void)Workspace->AuditionClip(clip);
        Workspace->DocumentError.clear();
        (void)Workspace->ClipEvents.OpenOrFocus(clip, Workspace->DocumentError);
        (void)Lenses->Events().Unpick();
        ShowLens(AnimationLens::Events);
        return;
    }
    if (key.starts_with(kScenarioDialKey))
    {
        ShowCard(CardSubject::Stage);
        return;
    }
    if (Sheet->Show(key))
        ShowCard(CardSubject::Document);
}

void AnimationWorkspace::ShowCard(CardSubject subject)
{
    Workspace->Rig.Navigation.Joint = -1;
    Subject = subject;
    Clock->ShowLab(Subject == CardSubject::Run && ShownRun == RunKind::Lab);
}

void AnimationWorkspace::ShowLens(AnimationLens lens)
{
    Lenses->Show(lens);
    Stage->Use(Lenses->ShownView().Tool);
    ShowCard(CardSubject::Lens);
}

bool AnimationWorkspace::OpenAsset(const ProjectFile& file)
{
    if (file.Subtype != "animation.rig")
        return OpenDocument(file.AssetPath);
    return OpenRigAsking(*Workspace, Prompts, file.AssetPath, [this] { ShowCard(CardSubject::Stage); });
}

void AnimationWorkspace::OpenRig(const std::string& path)
{
    (void)OpenRigAsking(*Workspace, Prompts, path, [this] { ShowCard(CardSubject::Stage); });
}

bool AnimationWorkspace::OpenDocument(const std::string& path)
{
    if (!Sheet->Open(path))
        return false;
    ShowCard(CardSubject::Document);
    return true;
}

bool AnimationWorkspace::CanClose() const
{
    return (Subject == CardSubject::Document && Sheet->ActiveRef().has_value())
        || (Subject == CardSubject::Lens && Lenses->Shown() == AnimationLens::Events && !EditedDocuments().empty());
}

void AnimationWorkspace::CloseEditedDocument()
{
    if (!CanClose())
        return;
    if (Subject == CardSubject::Lens)
    {
        CloseEvents(EditedDocuments().front());
        return;
    }
    Sheet->CloseActive([this](const std::string&) {
        if (Workspace->Documents.Active() == nullptr && Subject == CardSubject::Document)
            ShowCard(CardSubject::Stage);
    });
}

void AnimationWorkspace::CloseEvents(const DocumentRef& events)
{
    std::vector<DocumentRef> changed;
    for (const DocumentRef& document : Sources.ChangedDocuments())
        if (document == events)
            changed.push_back(document);
    AskAboutDocuments(Prompts, "Close " + Workspace->ClipEvents.DocumentLabel(events.Key), changed,
                      [this, clip = events.Key](DirtyDisposition disposition) {
                          Workspace->DocumentError.clear();
                          if (!Workspace->ClipEvents.Close(clip, disposition, Workspace->DocumentError))
                              return;
                          (void)Lenses->Events().Unpick();
                          ShowCard(CardSubject::Stage);
                      });
}

WorkspaceViewFacet AnimationWorkspace::Viewing() const
{
    return { .Projection = Workspace->Viewport.Source == AnimationViewportSource::Simulation ? "Simulation"
                                                                                            : "Audition" };
}

std::vector<WorkspaceResourceFacet> AnimationWorkspace::Resources()
{
    std::string label;
    if (!Workspace->Rig.Path.empty())
    {
        label = std::string(PathLeaf(Workspace->Rig.Path));
        if (Workspace->Rig.Simulation.IsOpen())
            label += " \xC2\xB7 " + Workspace->Rig.Simulation.Scenario().Name;
    }
    return { { .Role = "Rig", .Primary = true, .Explorer = "anim_rigs", .Active = { .Label = label } } };
}

WorkspaceSelectionFacet AnimationWorkspace::Selection()
{
    const SkeletonData& skeleton = Workspace->Audition.Session.Skeleton();
    const int joint = Workspace->Rig.Navigation.Joint;
    if (joint >= 0 && static_cast<std::size_t>(joint) < skeleton.Joints.size())
    {
        const std::string& name = skeleton.Joints[static_cast<std::size_t>(joint)].Name;
        return { .Title = name.empty() ? std::string("Unnamed joint") : name,
                 .Sections = { { .Heading = {}, .Source = Bone.get() } } };
    }
    if (Subject == CardSubject::Lens)
        if (std::optional<WorkspaceSelectionFacet> card = Lenses->ShownView().Card())
            return *std::move(card);
    if (Subject == CardSubject::Run)
    {
        const RunView& run = RunOf(ShownRun);
        return { .Title = std::string(run.Title), .Sections = { { .Heading = {}, .Source = run.Source } }, .Primary = true };
    }
    if (Subject == CardSubject::NewRig)
        return { .Title = "New rig", .Sections = { { .Heading = {}, .Source = Creation.get() } } };
    if (Subject == CardSubject::NewDocument)
        return { .Title = "New animation document", .Sections = { { .Heading = {}, .Source = NewDocument.get() } } };
    if (const DataDocument* document = Workspace->Documents.Active(); Subject == CardSubject::Document && document)
        return { .Title = std::string(PathLeaf(document->VirtualPath())),
                 .Actions = { "file.save", std::string(kCloseAnimationDocument) },
                 .Sections = Sheet->Sections(),
                 .Focus = Sheet->RevealedField() };

    const bool rigOpen = Workspace->Rig.Simulation.IsOpen() && !Workspace->Rig.Path.empty();
    WorkspaceSelectionFacet stage;
    stage.Title = rigOpen                              ? std::string(PathLeaf(Workspace->Rig.Path))
                  : !Workspace->Audition.MeshPath.empty() ? std::string(PathLeaf(Workspace->Audition.MeshPath))
                                                      : std::string("Stage");
    stage.Sections.push_back({ .Heading = "Audition", .Source = Audition.get() });
    if (rigOpen)
    {
        stage.Sections.push_back({ .Heading = "Scenario", .Source = Scenario.get() });
        stage.Actions = { "animation.scenario.save", "animation.scenario.revert" };
        if (!Undeclared.empty())
            stage.Actions.push_back(std::string(kDeclareAction));
        stage.Details.push_back({ .Heading = "Rig report", .Source = RigReport.get() });
    }
    return stage;
}
