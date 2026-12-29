#include "LevelWorkspace.h"
#include "workspace/ProposalTray.h"

#include "operations/EditorOperations.h"
#include "operations/LevelOperations.h"
#include "operations/EntityRecords.h"
#include "operations/LevelTarget.h"
#include "operations/ViewOperations.h"
#include "operations/WorldQueries.h"

#include "actions/ActionCatalog.h"
#include "notices/NoticeQueue.h"
#include "project/GameConfiguration.h"
#include "project/MaterialLibraryActions.h"
#include "project/ProjectFiles.h"

#include "viewport/EditorViewportCameraSystem.h"
#include "workspace/HeldResources.h"
#include "workspace/LevelHearing.h"
#include "workspace/LevelBreadcrumb.h"
#include "workspace/BrushCutProblems.h"
#include "workspace/SpawnedPrefabChecks.h"
#include "tools/ToolRegistry.h"
#include "input/ViewportToolDispatcher.h"
#include "input/OriginViewportStamp.h"
#include "input/SdlEventTranslation.h"
#include "data/DataDocumentStore.h"
#include "document/DocumentFileActions.h"
#include "document/DocumentSerialization.h"
#include "CookTransport.h"
#include "LightingReportFeed.h"
#include "SelectionGlbExport.h"
#include "EditorCookRuntime.h"
#include "EditorTheme.h"
#include "project/MaterialLibrary.h"
#include "project/ModuleComponents.h"

#include "render/EditorRenderFeature.h"
#include "ui/CookProfilesModal.h"
#include <ui/UiService.h>
#include <world/identity/PersistentIdComponent.h>
#include "ui/EditorUiStyle.h"
#include "workspace/MaterialDrop.h"
#include "render/RenderFeatureDetach.h"
#include "documents/DocumentSourceSet.h"
#include "render/SceneThumbnailCache.h"
#include "actions/ActionOffer.h"
#include "actions/ContextMenuModel.h"
#include "selection/commands/SelectCommand.h"
#include "resources/ResourceActions.h"
#include "authoring/PrefabMaking.h"
#include "project/ProjectFileSteps.h"
#include "document/EditorSceneComponentRules.h"
#include "authoring/ComponentPropertySource.h"
#include "authoring/PlaceIcons.h"
#include "workspace/ElementVerbs.h"
#include "workspace/FaceUvSource.h"
#include "workspace/MaterialExplorer.h"
#include "workspace/PrefabExplorer.h"
#include "workspace/EntityVerbs.h"
#include "workspace/DecisionAgentChecklist.h"
#include "workspace/UndeclaredEntityTags.h"
#include "workspace/LightingDiagnostics.h"
#include "workspace/HierarchyOutline.h"
#include "workspace/PartitionOutline.h"
#include "workspace/SceneCompositionProblems.h"
#include "workspace/SceneEnvelopeProperties.h"
#include "workspace/SceneSettingsSource.h"

#include <render/GamePresentationLayer.h>
#include "workspace/PropertyHandles.h"
#include "workspace/WorldMapMode.h"
#include "presenters/MapSurface.h"
#include "viewport/ViewArrangementSettings.h"
#include "workspace/WorldExplorer.h"
#include "document/EntityNameComponent.h"
#include "workspace/SelectionSummary.h"
#include "workspace/ManipulationActions.h"
#include "tools/ToolActions.h"
#include "tools/ToolParameterSource.h"
#include "ui/RadialMenuScreen.h"
#include "ui/LevelViewSurface.h"
#include "workspaces/WorkspaceWindow.h"

#include <SDL3/SDL.h>


#include <app/Engine.h>
#include <core/console/ConsoleService.h>
#include <graphics/vulkan/GraphicsServices.h>
#include <graphics/vulkan/Renderer.h>
#include <platform/SdlWindow.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>


namespace
{
constexpr std::string_view kEditorRenderFeatureId = "editor_render";
// Commands capture this workspace and go with it; its cvars are archived
// settings registered under "editor" and outlive it.
constexpr std::string_view kCommandOwner = "editor.level";
constexpr std::string_view kLevelOperations = "level";
constexpr std::string_view kWorldOperations = "world";
constexpr std::string_view kViewOperations = "view";
} // namespace

ActionDefinition NewLevelAction()
{
    return { .Id = "file.new", .Label = "New Level", .Category = "File",
             .DefaultChords = { { SDLK_N, { .Ctrl = true } } } };
}

ActionDefinition NewWorldAction()
{
    return { .Id = "file.new_world", .Label = "New World", .Category = "File" };
}

LevelWorkspace::LevelWorkspace(Engine& engine,
                               SdlWindow& window,
                               ProjectDescriptor* project,
                               Game* module,
                               MaterialLibrary& materials,
                               DocumentSourceSet& documents, const DataDocumentStore& dataDocuments,
                               ProjectFileSteps* projectFiles,
                               ActionCatalog& actions, PromptQueue& prompts, ProblemList& problems,
                               NoticeQueue& notices, AssetPictures& pictures,
                               EditorOperations& operations)
    : Documents(documents)
    , DataDocuments(dataDocuments)
    , ProjectFiles(projectFiles)
    , Operations(operations)
    , Prompts(prompts.MakeAsker())
    , Problems(problems)
    , Notices(notices)
    , Catalog(actions)
    , Materials(&materials)
    , Project(project)
    , GameAudio(GameConfigurationOf(module).Audio)
    , Pictures(pictures)
{
    EnginePtr = &engine;
    Window = &window;
    PrimaryWindow = &window;
    Assets = &engine.Content().Assets();

    RegisterDocumentSerializers();
    // Before the document is created, so its World registers storage for the
    // module's components.
    Module = std::make_unique<ModuleComponents>(module);
    Problems.Publish("components", UnknownPlaceIcons(EditorSceneSerializers()));

    BuildDocument();
    BuildOperations();
    // After the document: an authored workflow presents editor state, and the
    // inspector's is the selection and the command stack the document owns.
    BuildAuthoredWorkflows();
    BuildPlayLoop();
    BuildFileActions();
    OfferDocumentActions();
    OfferPrefabCreation();
    BuildSelectionSources();
    BuildViewControls();
    BuildWheels();
    BuildRouter();
    BuildViewportRendering();
    BuildUi();
    CookControls = std::make_unique<CookTransport>(*CookRuntime, ProfilesModal.get(),
                                                   [this] { Workspace->ResolvePendingEdits(); });
    CookControls->Offer(Catalog, ActionHandlers);
}

LevelWorkspace::~LevelWorkspace()
{
    Operations.Retire(kViewOperations);
    Operations.Retire(kWorldOperations);
    Operations.Retire(kLevelOperations);
    EnginePtr->Console().Registry().UnregisterOwner(kCommandOwner);
    // Before the render feature that owns the studio goes.
    ScenePictures = {};
    if (Window != nullptr)
        SetRelativeMouseMode(*Window, false);
    // Its problems go with it.
    Problems.Clear("world");
    Problems.Clear("lighting");
    Problems.Clear("components");
    Problems.Clear("brush cuts");
    Problems.Clear("scene composition");
    Problems.Clear("decals");
    Problems.Clear("play");
    Problems.Clear("prefab spawns");
    Problems.Clear("decisions");

    // An edit still open ends while what it edits is alive; then everything
    // bound to the workspace goes before the workspace does.
    if (Workspace != nullptr)
        Workspace->CancelOpenEdits();
    Decisions.reset();
    Lighting.reset();
    MapMode.reset();
    Hierarchy.reset();
    SceneSettings.reset();
    SceneEnvelopeRows.reset();
    Partition.reset();
    WorldOutline.reset();
    Entities.reset();
    PrefabsExplorer.reset();
    MaterialsExplorer.reset();
    Handles.reset();
    ComponentEdits.reset();
    Components.reset();
    Uv.reset();
    Verbs.reset();
    ToolParameters.reset();

    // The cook runtime and Files reference Workspace/Commands/Materials/Project;
    // tear them down before that state goes away.
    Files.reset();
    CookControls.reset();
    Hearing.reset();
    CookRuntime.reset();
    // Before Workspace, not after: the render feature holds references straight
    // into it -- the world document, the viewport layout, grid and world-view
    // settings, a lambda reading the manipulator session, and five sub-renderers
    // bound to selection, mesh-edit, overlay, preview and affordance state. Its
    // Teardown touches none of them today, which is the only reason the previous
    // order survived; nothing enforced that, and the next line added to Teardown
    // would have made it a use-after-free. The renderer would otherwise hold the
    // feature until ~Renderer, long after all of this is gone.
    WheelScreen.reset();
    ViewSurface.reset();
    DetachRenderFeature(*EnginePtr, RenderFeature);
    LevelDocument.reset();
    Workspace.reset();
    // After the documents, not before: their worlds hold things the module
    // compiled, and the document destructor is what runs them. The module
    // itself is unmapped by its owner, after this.
    Module.reset();
    Commands.reset();
    Router.reset();
    Navigation.reset();
}

void LevelWorkspace::BuildDocument()
{
    Engine& engine = *EnginePtr;
    Commands = std::make_unique<CommandStack>();
    Workspace = std::make_unique<EditorWorkspace>(engine.Logging(), *Commands);
    CameraSystem = std::make_unique<EditorViewportCameraSystem>(Workspace->Layout);
    LevelDocument = std::make_unique<LevelDocumentSource>(*Workspace, *Commands, Documents);
    if (Assets)
    {
        Workspace->World.SetAssetEnvironment(*Assets);
        if (GamePresentation == nullptr)
            GamePresentation = std::make_unique<GamePresentationLayer>(*Assets);
        Workspace->GamePresentation = GamePresentation.get();
    }
    Workspace->Layout.OnResize(Window->GetExtent().Width, Window->GetExtent().Height);
}

void LevelWorkspace::BuildOperations()
{
    SelectionEvents = Workspace->Selection.Subscribe([this](const SelectionSnapshot& snapshot) {
        Operations.Emit(JsonValue(JsonValue::Object{
            { "event", JsonValue("selection") },
            { "selected", SelectionJson(Workspace->ActiveDocument(), snapshot.Items) } }));
    });
    std::vector<std::string> errors;
    if (!Operations.Register(std::string(kLevelOperations), LevelOperations(Workspace->Level, Operations), errors)
        || !Operations.Register(std::string(kWorldOperations), WorldOperations(Workspace->World), errors)
        || !Operations.Register(std::string(kViewOperations), ViewOperations({ Workspace->World, Workspace->Layout, Workspace->Selection, Workspace->Commands }), errors))
        for (const std::string& error : errors)
            EnginePtr->Logging().GetLogger<LevelWorkspace>().Error("operations: {}", error);
}

void LevelWorkspace::BuildPlayLoop()
{
    Engine& engine = *EnginePtr;
    CookRuntime = std::make_unique<EditorCookRuntime>(engine, Workspace->World,
                                                      Project ? &*Project : nullptr,
                                                      Assets ? &*Assets : nullptr);
    CookRuntime->RegisterConsoleCommands(engine.Console().Registry(), kCommandOwner);
    CookRuntime->GetSession().SetSaveGate([this](std::string& error) { return Documents.SaveChanged(error); });
    CookRuntime->GetSession().SetSceneObserver([this](const EditorDocument& scene) { SpawnChecks.Check(scene); });
    if (Assets != nullptr && Assets->AudioClips != nullptr)
        BuildHearing();
}

void LevelWorkspace::BuildHearing()
{
    Hearing = std::make_unique<LevelHearing>(LevelHearing::Services{ .Logging = EnginePtr->Logging(),
                                                                     .Tasks = EnginePtr->Tasks(),
                                                                     .Clips = *Assets->AudioClips,
                                                                     .Definitions = Assets->DataAssets,
                                                                     .Notices = Notices },
                                             *Workspace, GameAudio);
    OfferAction(Catalog, ActionHandlers, { .Id = "view.hear_selected", .Label = "Hear Selected", .Category = "View" },
                { .Invoke = [this] { Hearing->TogglePlaying(); }, .Checked = [this] { return Hearing->IsPlaying(); } });
}

void LevelWorkspace::UpdateHearing(double seconds)
{
    if (Hearing == nullptr)
        return;
    CookSession& cook = CookRuntime->GetSession();
    Hearing->Update(Hearing->NeedsAcoustics() ? cook.FocusPublication() : std::nullopt, cook.PublicationSerial(), seconds);
    if (RenderFeature != nullptr)
        RenderFeature->SetAcousticLines(Hearing->DrawnAcoustics());
}

void LevelWorkspace::BuildFileActions()
{
    Engine& engine = *EnginePtr;
    const std::vector<std::filesystem::path> folders =
        Project ? Project->ContentFolders() : std::vector<std::filesystem::path>{};
    // Scene instances resolve their asset:// sources against the same roots.
    Workspace->World.SetContentRoots(folders);
    // Baking writes a mesh asset into the project, so the selection actions get
    // the asset environment once it exists (they stay inert without one).
    if (Assets && !folders.empty())
        Workspace->Actions.SetAssetEnvironment(*Assets, folders.front().string(),
                                               engine.Logging());
    Files = std::make_unique<DocumentFileActions>(
        *Window, Workspace->World, [this] { Workspace->ResolvePendingEdits(); },
        *Materials, Project ? Project->ContentRoots : std::vector<std::string>{}, Workspace->Selection, Workspace->MeshEdit);
    Files->RegisterCommands(engine.Console().Registry(), kCommandOwner);
}

void LevelWorkspace::OfferDocumentActions()
{
    // Escape reaches its handler only when no drag is in flight (the viewport
    // dispatcher consumes it to cancel one), so it climbs the editing context
    // one level per press.
    OfferAction(Catalog, ActionHandlers, StepBackAction(), { .Invoke = [this] { Workspace->EscapeStep(); } });
    OfferAction(Catalog, ActionHandlers, DeleteAction(), { .Invoke = [this] {
                    const EditorWorkspace::Deletion deletion = Workspace->DeleteSelection();
                    if (!deletion.WhyNot.empty())
                        Notices.Post(deletion.WhyNot, NoticeTone::Warning, NoticeClockNow());
                } });
    OfferAction(Catalog, ActionHandlers, DuplicateAction(),
                { .Invoke = [this] { Workspace->Actions.Duplicate(/*asInstance*/ false); } });
    const ActionOffers edit{ Catalog, ActionHandlers, "Edit" };
    edit({ .Id = "edit.select_all", .Label = "Select All", .DefaultChords = { { SDLK_A, { .Ctrl = true } } } },
         { .Invoke = [this] { Workspace->SelectAll(); } });
    edit({ .Id = "edit.repeat", .Label = "Repeat Last", .DefaultChords = { { SDLK_R, { .Ctrl = true } } } },
         { .Invoke = [this] { Workspace->Actions.RepeatLast(); } });

    OfferAction(Catalog, ActionHandlers, SaveAction(), { .Invoke = [this] { Files->Save(); } });
    OfferAction(Catalog, ActionHandlers, NewLevelAction(),
                { .Invoke = [this] { AfterSettlingChanges([this] { Files->New(); }); } });
    OfferAction(Catalog, ActionHandlers, NewWorldAction(),
                { .Invoke = [this] { AfterSettlingChanges([this] { Files->NewWorld(); }); } });
    const ActionOffers file{ Catalog, ActionHandlers, "File" };
    file({ .Id = "file.open", .Label = "Open...", .DefaultChords = { { SDLK_O, { .Ctrl = true } } } },
         { .Invoke = [this] { AfterSettlingChanges([this] { Files->RequestOpen(); }); } });
    file({ .Id = "file.save_as", .Label = "Save As..." }, { .Invoke = [this] { Files->RequestSaveAs(); } });
}

void LevelWorkspace::OfferPrefabCreation()
{
    if (ProjectFiles == nullptr)
        return;
    NewPrefab = std::make_unique<PrefabCreation>([this](const PrefabOrder& order, std::string& error) {
        error = MakePrefabAndOpen(order);
        return error.empty();
    });
    OfferAction(Catalog, ActionHandlers, { .Id = "file.new_from_this", .Label = "New Prefab from This", .Category = "File" },
                { .Invoke = [this] {
                      AfterSaving([this] {
                          if (const std::optional<ProjectFile> file = FindProjectFile(
                                  ProjectFiles->ContentRoots(), Workspace->World.FocusDocument().SourceAssetPath()))
                              AskForPrefabFrom(*file);
                      });
                  },
                  .Enabled = [this] {
                      return !Workspace->World.IsWorld() && !Workspace->World.FocusDocument().SourceAssetPath().empty();
                  } });
}

bool LevelWorkspace::CreateFrom(const ProjectFile& prefab)
{
    if (NewPrefab == nullptr)
        return false;
    AfterSettlingChanges([this, prefab] { AskForPrefabFrom(prefab); });
    return true;
}

void LevelWorkspace::AskForPrefabFrom(const ProjectFile& prefab)
{
    const EditorDocument& open = Workspace->World.FocusDocument();
    const std::span<const std::filesystem::path> roots = ProjectFiles->ContentRoots();
    SceneSourceCache sources({ roots.begin(), roots.end() });
    std::string error;
    std::optional<std::vector<NamedDefinition>> definitions = DefinitionsOfPrefab(
        prefab.AssetPath, sources, EditorSceneComponentRules(open.GetRegistry().Components), DataDocuments, error);
    if (!definitions.has_value())
        return Notices.Post(error, NoticeTone::Warning, NoticeClockNow());
    NewPrefab->Begin(prefab.AssetPath, AssetIdOf(prefab), std::move(*definitions), open.SourceAssetPath());
}

void LevelWorkspace::CloseOutdatedPrefabCard()
{
    if (NewPrefab == nullptr || !NewPrefab->IsAsking())
        return;
    const bool stillOpen = NewPrefab->IsAskingOver(Workspace->World.FocusDocument().SourceAssetPath());
    if (stillOpen && !Workspace->World.IsDirty())
        return;
    NewPrefab->Cancel();
    if (stillOpen)
        Notices.Post("The new prefab was not made: what is open here has changed since", NoticeTone::Warning,
                     NoticeClockNow());
}

std::string LevelWorkspace::MakePrefabAndOpen(const PrefabOrder& order)
{
    if (LevelHasChanges())
        return std::format("{} has unsaved changes; save them first.", LevelDocument->DocumentLabel(LevelDocumentSource::kKey));
    const std::span<const std::filesystem::path> roots = ProjectFiles->ContentRoots();
    SceneSourceCache sources({ roots.begin(), roots.end() });
    const EditorSceneComponentRules rules(Workspace->World.FocusDocument().GetRegistry().Components);
    if (std::string refused = MakePrefab(order, sources, rules, DataDocuments, *ProjectFiles); !refused.empty())
        return refused;
    (void)Files->OpenSceneSource(order.Scene.To);
    return {};
}

void LevelWorkspace::BuildSelectionSources()
{
    Verbs = std::make_unique<ElementVerbs>(*Workspace, [this] {
        if (Window != nullptr)
            ExportSelectionGlb(*Window, *Workspace, EnginePtr->Logging().GetLogger<LevelWorkspace>());
    });
    Verbs->Offer(Catalog, ActionHandlers);
    Uv = std::make_unique<FaceUvSource>(*Workspace, Materials);
    Uv->Offer(Catalog, ActionHandlers);
    Components = std::make_unique<ComponentPropertySource>(Workspace->World, Workspace->Selection, *Commands,
                                                           Workspace->Affordances->Registry());
    Components->PointWith(
        [this](EntityPick pick) { return Workspace->Interaction.PickEntity(std::move(pick)); });
    // The sheet's title is the name and its subtitle the id.
    Components->ShowElsewhere({ ResolveComponentTypeId<EntityNameComponent>(),
                                ResolveComponentTypeId<PersistentIdComponent>() });
    ComponentEdits = Workspace->RegisterPendingEdit({ [this] { return Components->HasOpenEdit(); },
                                                      [this] { Components->CommitOpenEdit(); },
                                                      [this] { Components->CancelOpenEdit(); } });
    Handles = std::make_unique<PropertyHandles>(*Workspace, *Components);
    const auto openScene = [this](const std::string& source) { return Files != nullptr && Files->OpenSceneSource(source); };
    Entities = std::make_unique<EntityVerbs>(*Workspace, openScene);
    Entities->Offer(Catalog, ActionHandlers);
    Entities->OfferZoneMoves(Catalog, ActionHandlers);
    WorldOutline = std::make_unique<WorldExplorer>(*Workspace);
    Partition = std::make_unique<PartitionOutline>(*Workspace);
    SceneEnvelopeRows = std::make_unique<SceneEnvelopeProperties>(*Workspace, openScene);
    SceneSettings = std::make_unique<SceneSettingsSource>(*Workspace);
    Hierarchy = std::make_unique<HierarchyOutline>(*Workspace, *WorldOutline, *Partition);
    ExplorerRows.Offer(Catalog, ActionHandlers, Hierarchy->Row());
    OfferAction(Catalog, ActionHandlers, MaterialRescanAction(), { .Invoke = [this] {
                    if (Materials == nullptr)
                        return;
                    Materials->Rescan(Materials->Roots());
                    // A rescan may follow a save that re-pointed a material's textures.
                    Pictures.Forget();
                } });
    OfferResourceActions(Catalog, ActionHandlers, Workspace->Resources, [this] { return HeldType(*Workspace); });
}

void LevelWorkspace::BuildViewControls()
{
    Navigation = std::make_unique<ViewportNavigation>(
        Workspace->Layout,
        [this](bool enabled)
        {
            // Fly-look only: hide the cursor and switch to relative mouse.
            if (Window != nullptr)
                SetRelativeMouseMode(*Window, enabled);
        });

    OfferManipulationActions(Catalog, ActionHandlers, *Workspace);
    ViewArrangement = std::make_unique<ViewArrangementSettings>(EnginePtr->Console().Registry());
    ViewArrangement->Offer(Catalog, ActionHandlers, Workspace->Layout);

    OfferToolActions(Catalog, ActionHandlers, [this] { return Workspace->Interaction.Tools.get(); });

    MapMode = std::make_unique<WorldMapMode>(*Workspace, *Partition, LevelDocument->Ref());
    MapMode->Offer(Catalog, ActionHandlers);

    ToolParameters = std::make_unique<ToolParameterSource>([this] { return Workspace->Interaction.Tools.get(); });
}

void LevelWorkspace::BuildWheels()
{
    // A wheel's key is held rather than pressed: its session owns both edges
    // and no handler claims the action, which is defined so the keymap, hints
    // and palette name it. The wheels place themselves against the same window
    // and open over the same scene test.
    const ActionOffers offer{ Catalog, ActionHandlers };
    offer({ .Id = "gizmo.wheel", .Label = "Transform Wheel", .Category = "Transform",
            .DefaultChords = { { SDLK_Z, {} } } },
          {});
    offer({ .Id = "context.wheel", .Label = "Context Wheel", .Category = "Edit",
            .DefaultChords = { { SDLK_SPACE, {} } } },
          {});
    {
        const auto chordFor = [&](std::string_view action, SDL_Keycode fallback)
        {
            const std::span<const KeyChord> chords = Catalog.Chords(action);
            return chords.empty() ? KeyChord{ .Key = fallback, .Mods = {} } : chords.front();
        };
        const auto frame = [this]
        {
            // The one place a wheel learns the window and the UI scale:
            // captured together at open, resolved once into its layout.
            const WindowExtent extent = Window->GetExtent();
            return RadialMenu::Frame{
                .Scale = EditorUi::UiScale,
                .Min = {},
                .Max = { static_cast<float>(extent.Width), static_cast<float>(extent.Height) },
            };
        };
        const auto pointerOnScene = [this](Vec2d pointer)
        {
            // The view whose rect holds the pointer, with nothing of the
            // window's UI over it. Which view is active or was focused last
            // plays no part.
            return MapMode->Content() == LevelContent::Views && Workspace->Layout.ResolveAt(pointer).IsValid()
                && !WindowUiCapture().Mouse;
        };
        ToolMenu = std::make_unique<ToolRegistryMenuModel>(*Workspace->Interaction.Tools);
        ToolWheel = std::make_unique<RadialMenuSession>(*ToolMenu, chordFor("tool.wheel", SDLK_Q), frame, pointerOnScene);
        GizmoMenu = std::make_unique<TransformModeMenuModel>([this] { return Workspace->Interaction.Manipulators; });
        GizmoWheel = std::make_unique<RadialMenuSession>(*GizmoMenu, chordFor("gizmo.wheel", SDLK_Z), frame, pointerOnScene);
        ContextMenu = std::make_unique<ContextMenuModel>(
            ContextMenuModel::Hooks{ .Aim = [this](Vec2d pointer) { AimAt(pointer); },
                                     .Selection = [this] { return Selection(); },
                                     .Actions = [this] { return WindowActions; },
                                     .Details = DetailsAction().Id,
                                     .Recent = [this](AssetType type) { return AssetsToHand(*Workspace, type, Pictures); },
                                     .Browse = [](AssetType type) {
                                         return type == AssetType::Material ? MaterialExplorerAction().Id
                                                                            : std::string{};
                                     } },
            Catalog);
        // Its entries are words and its hub reads out values: a roomier wheel.
        ContextWheel = std::make_unique<RadialMenuSession>(*ContextMenu, chordFor("context.wheel", SDLK_SPACE), frame,
                                                           pointerOnScene,
                                                           RadialMenu::Proportions{ .Radius = 112.0f, .Hub = 60.0f,
                                                                                    .Button = 44.0f });
    }
}

void LevelWorkspace::BuildRouter()
{
    Router = std::make_unique<InputRouter>();
    // The map, while it shows, takes the pointer and Escape from everything
    // under it.
    Router->AddHandler([this](const InputEvent& e, PointerCapture&) { return MapMode->OnInput(e); });
    // The wheels sit under the guard (a focused text field keeps its letters)
    // and above everything else: an open wheel owns the pointer and the keys,
    // which is also what keeps the other wheel closed, and each yields its key
    // to any gesture already holding the pointer.
    Router->AddHandler([this](const InputEvent& e, PointerCapture& cap) { return ToolWheel->OnInput(e, cap); });
    Router->AddHandler([this](const InputEvent& e, PointerCapture& cap) { return GizmoWheel->OnInput(e, cap); });
    Router->AddHandler([this](const InputEvent& e, PointerCapture& cap) { return ContextWheel->OnInput(e, cap); });
    // A selected object's handles are taken before the tools, so a knob is
    // dragged rather than a brush drawn over it.
    Router->AddHandler([this](const InputEvent& e, PointerCapture& cap) { return Handles->OnInput(e, cap); });
    DividerDrag = std::make_unique<ViewDividerDrag>(
        [this] {
            return ViewDividerDrag::Arrangement{ .Kind = ViewArrangement->Kind(),
                                                 .Content = ContentRect,
                                                 .Divider = ViewArrangement->Divider() };
        },
        [this](Vec2d divider) { ViewArrangement->SetDivider(divider); });
    Router->AddHandler([this](const InputEvent& e, PointerCapture& cap) { return DividerDrag->OnInput(e, cap); });
    Router->AddHandler([this](const InputEvent& e, PointerCapture& cap) { return Navigation->OnInput(e, cap); });
    Router->AddHandler([this](const InputEvent& e, PointerCapture& cap) { return Workspace->Interaction.Dispatcher->OnInput(e, cap); });
}

void LevelWorkspace::BuildViewportRendering()
{
    Engine& engine = *EnginePtr;
    ConsoleService& console = engine.Console();

    EditorRenderFeature::RegisterCVars(console.Registry());

    auto renderFeature = std::make_unique<EditorRenderFeature>(
        Workspace->Layout,
        Workspace->World,
        *Workspace->Affordances,
        Workspace->Selection,
        Workspace->MeshEdit,
        Workspace->Interaction.Overlay,
        Workspace->Interaction.Preview,
        Workspace->Interaction.Placement,
        [this]() -> const ManipulatorSession* { return Workspace->Interaction.Manipulators; },
        Workspace->Grid,
        Workspace->WorldView,
        engine.Logging(),
        console.Registry(),
        Assets ? &Assets->Assets : nullptr,
        Assets ? &Assets->Registry : nullptr,
        Assets ? &*Assets : nullptr);
    renderFeature->SetGamePresentation(GamePresentation.get());
    renderFeature->SetDraftSource([this] {
        LevelTarget& level = Workspace->Level;
        const LevelDraft* draft = level.PreviewedDraft();
        return EditorRenderFeature::ShownDraft{ draft, draft != nullptr ? level.BaseOf(*draft) : nullptr };
    });
    // Set up before any panel is built against it, so a feature that fails to
    // set up leaves nothing holding its caches.
    RenderFeature = AttachRenderFeature(engine, std::move(renderFeature), kEditorRenderFeatureId);
    if (RenderFeature == nullptr)
        engine.Logging().GetLogger<LevelWorkspace>().Error(
            "viewport render feature failed to set up; viewports will not draw");
}

void LevelWorkspace::BuildUi()
{
    Engine& engine = *EnginePtr;


    // The views show what the render feature draws, and attaching hands back
    // nothing when the renderer never came up: an editor with no views is what
    // a dead renderer means anyway.
    if (RenderFeature != nullptr)
    {
        if (UiService* ui = engine.TryUi(); ui != nullptr && ui->IsReady())
        {
            ViewSurface = std::make_unique<LevelViewSurface>(*ui, Workspace->Layout, Workspace->Interaction.Overlay,
                                                             Workspace->Interaction.Marquee, RenderFeature);
            WheelScreen = std::make_unique<RadialMenuScreen>(*ui);
            MapScreen = std::make_unique<MapSurface>(*ui);
        }
    }
    else
    {
        engine.Logging().GetLogger<LevelWorkspace>().Warn("no viewport render feature; the views are unavailable");
    }
    {
        std::vector<std::filesystem::path> sceneRoots;
        if (Project)
            sceneRoots = Project->ContentFolders();
        if (SceneThumbnailCache* cache = RenderFeature != nullptr ? RenderFeature->SceneThumbnails() : nullptr)
        {
            UiService* ui = engine.TryUi();
            cache->SetContentRoots(sceneRoots);
            cache->SetUi(ui != nullptr && ui->IsReady() ? ui : nullptr);
            ScenePictures = Pictures.Provide(".sscene", *cache);
        }
        MaterialsExplorer = std::make_unique<MaterialExplorer>(*Workspace);
        ExplorerRows.Offer(Catalog, ActionHandlers, MaterialsExplorer->Row());
        Workspace->World.OnSourcesSaved = [this](std::span<const std::string> saved) {
            SpawnChecks.CheckSaved(Workspace->World, saved);
            if (CookRuntime != nullptr)
                CookRuntime->GetSession().RecookDependents(saved);
            if (RenderFeature == nullptr)
                return;
            if (SceneThumbnailCache* cache = RenderFeature->SceneThumbnails())
                cache->Invalidate(saved);
            if (PlacementGhost* ghost = RenderFeature->PlacementGhosts())
                ghost->Invalidate(saved);
        };
        PrefabsExplorer = std::make_unique<PrefabExplorer>(*Workspace);
        ExplorerRows.Offer(Catalog, ActionHandlers, PrefabsExplorer->Row());
    }
    Proposals = std::make_unique<ProposalTray>(
        Workspace->Level, Operations, Notices,
        Project != nullptr ? std::filesystem::path(Project->Directory) / ".proposals" : std::filesystem::path{});
    ExplorerRows.Offer(Catalog, ActionHandlers, Proposals->Row());
    Proposals->Offer(Catalog, ActionHandlers);
    Lighting = std::make_unique<LightingDiagnostics>(*Workspace, *Commands,
                                                     LightingReportsFrom(RenderFeature, *CookRuntime));
    Lighting->Offer(Catalog, ActionHandlers);
    BuildEntityChecks();
}

void LevelWorkspace::BuildEntityChecks()
{
    if (Assets != nullptr)
        Decisions = std::make_unique<DecisionAgentChecklist>(*Workspace, *Components, *Assets, DataDocuments);
    if (TagDeclarations* tags = DataDocuments.Tags())
        UndeclaredTags = std::make_unique<UndeclaredEntityTags>(*Workspace, *Components, *tags, [this](std::string refusal) {
            if (!refusal.empty())
                Notices.Post(std::move(refusal), NoticeTone::Warning, NoticeClockNow());
        });
}

bool LevelWorkspace::OwnsDocument(const DocumentRef& document) const
{
    return document.Source == LevelDocument.get();
}

bool LevelWorkspace::UndoStagedEdit()
{
    // A live preview is undone by itself, as the command stack defines: the
    // committed step before it stays for the next undo.
    if (!Commands->HasPendingEdit())
        return false;
    Commands->Undo();
    return true;
}

bool LevelWorkspace::HasStagedEdit() const
{
    return Commands->HasPendingEdit();
}

void LevelWorkspace::AfterSettlingChanges(std::function<void()> proceed)
{
    AskAboutChanges(Prompts, LevelHasChanges(), LevelDocument->DocumentLabel(LevelDocumentSource::kKey),
                    [this, proceed = std::move(proceed)](DirtyDisposition disposition) {
                        if (disposition == DirtyDisposition::Save && !SaveLevel())
                            return;
                        if (disposition == DirtyDisposition::Discard)
                            LevelDocument->DiscardDocument(LevelDocumentSource::kKey);
                        proceed();
                    });
}

void LevelWorkspace::AfterSaving(std::function<void()> proceed)
{
    if (!LevelHasChanges())
        return proceed();
    Prompts.Ask({ .Title = "Unsaved changes",
                  .Message = std::format("{} has unsaved changes, and a new prefab is made from what is saved.",
                                         LevelDocument->DocumentLabel(LevelDocumentSource::kKey)),
                  .Choices = { { "save", "Save" }, { "cancel", "Cancel" } },
                  .Answer = [this, proceed = std::move(proceed)](std::string_view answer, std::string_view) {
                      if (answer == "save" && SaveLevel())
                          proceed();
                  } });
}

bool LevelWorkspace::LevelHasChanges() const
{
    std::vector<DocumentRef> changed;
    LevelDocument->AppendChangedDocuments(changed);
    return !changed.empty();
}

bool LevelWorkspace::SaveLevel()
{
    // A save that did not write says why itself, in its follow-up.
    const DocumentSaveStatus status = Documents.Save(LevelDocument->Ref()).Status;
    return status == DocumentSaveStatus::Saved || status == DocumentSaveStatus::SavedWithProblems;
}

void LevelWorkspace::Tick(FrameUpdateContext& ctx)
{
    // The layout follows the window it is placed in, whether or not it is
    // showing, so it is right the moment its tab comes forward.
    if (Window != nullptr)
    {
        const WindowExtent extent = Window->GetExtent();
        if (extent.Width != LayoutExtent.Width || extent.Height != LayoutExtent.Height)
        {
            Workspace->Layout.OnResize(extent.Width, extent.Height);
            LayoutExtent = extent;
        }
    }
    // The fly camera reads held keys, which belong to the workspace in front.
    if (Visible)
        CameraSystem->FrameUpdate(ctx);
    ProcessFrame(ctx.WallDeltaSeconds);
}

void LevelWorkspace::AimAt(Vec2d pointer)
{
    const EditorViewport* viewport = Workspace->Layout.Find(Workspace->Layout.ResolveAt(pointer));
    if (viewport == nullptr)
        return;
    const SelectableRef picked =
        Workspace->Picking.Pick(*viewport, pointer, Workspace->World.FocusDocument().GetScene(),
                                EditModePickRequest(Workspace->MeshEdit.GetElementKind(),
                                                    Workspace->Selection.GetPrimarySelection()));
    // Nothing there, or something already selected: the wheel is about the selection.
    const std::span<const SelectableRef> selected = Workspace->Selection.GetSelection();
    if (!picked.IsValid() || std::ranges::find(selected, picked) != selected.end())
        return;
    SelectionSnapshot only;
    only.Primary = picked;
    only.Items.push_back(picked);
    Workspace->Commands.Execute(std::make_unique<SelectCommand>(Workspace->Selection, std::move(only)));
}

void LevelWorkspace::MoveTo(const WorkspaceWindow& window)
{
    WindowActions = window.Actions;
    if (window.Window != nullptr && window.Window != Window)
    {
        if (Window != nullptr)
            SetRelativeMouseMode(*Window, false);
        Window = window.Window;
        if (Files != nullptr)
            Files->SetWindow(*Window);
    }
    if (ViewSurface != nullptr)
        ViewSurface->MoveTo(window.Content);
    if (MapScreen != nullptr)
        MapScreen->MoveTo(window.Content);
    if (WheelScreen != nullptr)
        WheelScreen->MoveTo(window.Overlay);
    if (ProfilesModal != nullptr)
        ProfilesModal->MoveTo(window.Interactive);
}

void LevelWorkspace::SetVisible(bool visible)
{
    if (Visible == visible)
        return;
    Visible = visible;
    if (ViewSurface != nullptr)
        ViewSurface->SetShown(visible);
    if (WheelScreen != nullptr)
        WheelScreen->SetShown(visible);
    // Going to the background is a focus loss: a fly-look releases the
    // pointer and a drag in flight is cancelled rather than left holding it.
    if (!visible && Hearing != nullptr)
        Hearing->StopPlaying();
    if (!visible && Router != nullptr)
    {
        InputEvent focusLost = FocusLostEvent{};
        (void)Router->Route(focusLost);
    }
}

void LevelWorkspace::HandlePlatformEvent(PlatformEventContext& ctx)
{
    if (Router != nullptr)
    {
        // Uniform routing: the UI-capture guard at the head of the chain decides
        // whether the UI owns this event (mouse or keyboard), so there is no
        // per-device special-casing here. Pointer events are stamped with their
        // origin viewport first, so navigation and tools never re-resolve it.
        std::optional<InputEvent> event = TranslateSdlEvent(ctx.Event);
        if (event.has_value() && Route(std::move(*event)) == InputConsumed::Yes)
            ctx.Handled = true;
    }
}

InputConsumed LevelWorkspace::Route(InputEvent event)
{
    if (Router == nullptr)
        return InputConsumed::No;
    StampOriginViewport(*Router, Workspace->Layout, event);
    return Router->Route(event);
}

void LevelWorkspace::BuildAuthoredWorkflows()
{
    UiService* ui = EnginePtr != nullptr ? EnginePtr->TryUi() : nullptr;
    if (ui == nullptr || !ui->IsReady() || Project == nullptr)
        return;
    ProfilesModal = std::make_unique<CookProfilesModal>(*ui, *Project);
}

void LevelWorkspace::ProcessFrame(double seconds)
{
    // Before the engine updates the UI: act on what the document asked for and
    // publish what it should now show, so a click and its answer land in the
    // same frame. This hook runs inside FramePhase::Update, which is where the
    // engine guarantees that ordering.
    if (CookControls != nullptr)
        CookControls->Update(Catalog, ActionHandlers);

    if (Entities != nullptr)
        Entities->OfferZoneMoves(Catalog, ActionHandlers);
    PublishProblems();
    for (const std::string& label : Workspace->Level.DropOrphanedDrafts())
        Notices.Post("The proposal '" + label + "' was dropped: the level it was for closed", NoticeTone::Warning,
                     NoticeClockNow());
    if (Files)
        Files->ProcessPending();
    CloseOutdatedPrefabCard();

    if (CookRuntime != nullptr)
        CookRuntime->Update(RenderFeature != nullptr ? RenderFeature->FocusQueueBuilder() : nullptr);

    // Rebuild the transient viewport overlay (selected-brush dimension labels)
    // before the UI panel draws it this frame, and keep the ortho views aligned
    // to the (possibly gizmo-dragged) grid frame.
    if (Workspace && Visible)
    {
        Workspace->UpdateOverlay();
        UpdateHearing(seconds);
        Workspace->SyncOrthoViewsToGridFrame();
    }

    // Every view's rect, target size and image for this frame, from where the
    // window last said the content shows; a view not shown loses its rect, so
    // ResolveAt never routes input to it.
    if (ViewSurface != nullptr)
        ViewSurface->Arrange(Visible ? ContentRect : Rect2d{}, ViewArrangement->Kind(), ViewArrangement->Divider(),
                             EditorUi::UiScale);
    if (Visible)
        Handles->Publish();
    const std::optional<MapDrawing> map = MapMode->Draw(ContentRect, Visible);
    if (MapScreen != nullptr)
        MapScreen->Present(map);
    // Only one wheel is ever open: each yields its key to the other.
    if (WheelScreen != nullptr)
    {
        if (ToolWheel->GetPhase() == RadialMenuPhase::Open)
            WheelScreen->Present(ToolWheel.get(), ToolMenu.get());
        else if (GizmoWheel->GetPhase() == RadialMenuPhase::Open)
            WheelScreen->Present(GizmoWheel.get(), GizmoMenu.get());
        else if (ContextWheel->GetPhase() == RadialMenuPhase::Open)
            WheelScreen->Present(ContextWheel.get(), ContextMenu.get());
        else
            WheelScreen->Present(nullptr, nullptr);
    }
}

WorkspaceDocumentFacet LevelWorkspace::Document() const
{
    if (Files == nullptr)
        return {};
    WorkspaceDocumentFacet facet{ .Label = Files->DocumentLabel() };
    if (LevelDocument != nullptr)
    {
        std::vector<DocumentRef> changed;
        LevelDocument->AppendChangedDocuments(changed);
        facet.Changed = !changed.empty();
    }
    return facet;
}

WorkspaceViewFacet LevelWorkspace::Viewing() const
{
    const EditorViewport* active = Workspace->Layout.Active();
    return { .Projection = active != nullptr ? active->GetDisplayLabel() : "",
             .Views = static_cast<int>(TileCount(ViewArrangement->Kind())) };
}

WorkspaceLocationFacet LevelWorkspace::Location() const
{
    return LevelBreadcrumb(*Workspace, Files != nullptr ? Files->DocumentLabel() : std::string{});
}

WorkspaceManipulationFacet LevelWorkspace::Manipulation() const
{
    return ManipulationOf(*Workspace);
}

WorkspaceSelectionFacet LevelWorkspace::Selection()
{
    if (Verbs == nullptr || Entities == nullptr || Uv == nullptr || Components == nullptr || Partition == nullptr || SceneSettings == nullptr || SceneEnvelopeRows == nullptr
        || Lighting == nullptr)
        return {};
    if (NewPrefab != nullptr && NewPrefab->IsAskingOver(Workspace->World.FocusDocument().SourceAssetPath()))
        return { .Title = "New Prefab", .Sections = { { .Heading = {}, .Source = NewPrefab.get() } } };
    WorkspaceSelectionFacet selection = SelectionOf(*Workspace, { .Verbs = *Verbs,
                                                                  .Entities = *Entities,
                                                                  .Uv = *Uv,
                                                                  .Components = *Components,
                                                                  .Partition = *Partition,
                                                                  .Envelope = *SceneEnvelopeRows,
                                                                  .Scene = *SceneSettings,
                                                                  .Lighting = *Lighting,
                                                                  .Decisions = Decisions.get(),
                                                                  .UndeclaredTags = UndeclaredTags != nullptr
                                                                      ? &UndeclaredTags->Rows()
                                                                      : nullptr });
    // With objects and elements held together, the mode decides which of them it is about.
    if (selection.Revision != 0)
        selection.Revision = Subjects.Of(std::format("{}#{}", selection.Revision,
                                                     static_cast<int>(Workspace->MeshEdit.GetElementKind())));
    // The view stays clear: what is selected is looked at through the context
    // wheel, and in full when asked for.
    selection.OnRequest = true;
    return selection;
}

UiInputCapture LevelWorkspace::WindowUiCapture() const
{
    UiService* ui = EnginePtr != nullptr ? EnginePtr->TryUi() : nullptr;
    return ui != nullptr && Window != nullptr ? ui->Capture(Window->GetId()) : UiInputCapture{};
}

void LevelWorkspace::PublishProblems()
{
    if (LevelDocument == nullptr)
        return;
    const DocumentRef document{ .Source = LevelDocument.get(), .Key = {} };
    if (Partition != nullptr)
        Problems.Publish("world", Partition->Problems(document));
    if (Lighting != nullptr)
        Problems.Publish("lighting", Lighting->Problems(document));
    Problems.Publish("brush cuts", BrushCutProblems(Workspace->World.FocusDocument(), document));
    Problems.Publish("scene composition", SceneCompositionProblems(Workspace->World.FocusDocument(), document));
    if (Assets != nullptr)
        Problems.Publish(
            "decals", DecalCrowding.Problems(Workspace->World.FocusDocument(), document, Assets->Materials));
    if (Decisions != nullptr)
        Problems.Publish("decisions", Decisions->Problems(document));
    if (UndeclaredTags != nullptr)
    {
        UndeclaredTags->Update();
        Problems.Publish("undeclared tags", UndeclaredTags->Problems(document));
    }
    Problems.Publish("unchosen tags", UnchosenTags.Problems(Workspace->World.FocusDocument(), document));
    Problems.Publish("prefab spawns", SpawnChecks.Problems(Workspace->World.FocusDocument(), document));
    if (CookRuntime != nullptr)
    {
        const PlayLoop& play = CookRuntime->GetPlayLoop();
        std::vector<Problem> problems(play.SceneFailures().begin(), play.SceneFailures().end());
        if (play.Stopped())
            problems.insert(problems.begin(), *play.Stopped());
        Problems.Publish("play", std::move(problems));
    }
}

bool LevelWorkspace::OpenAsset(const ProjectFile& file)
{
    if (Files == nullptr)
        return false;
    if (NewPrefab != nullptr)
        NewPrefab->Cancel();
    if (file.Extension == ".sworld")
    {
        Files->OpenFile(file.FilePath.string());
        return true;
    }
    return Files->OpenSceneSource(file.AssetPath);
}

bool LevelWorkspace::DropAsset(const ProjectFile& file, Vec2d point)
{
    const EditorViewport* viewport = Workspace->Layout.Find(Workspace->Layout.ResolveAt(point));
    if (viewport == nullptr || MapMode->Content() != LevelContent::Views)
        return false;
    if (file.Extension == ".smat")
        return DropMaterial(*Workspace, *viewport, point,
                            AssetRef{ AssetType::Material, file.AssetPath, AssetIdOf(file) });
    if (!TakesCarry(file))
        return false;
    // Let go before the views took the carry: the same carry, handed over and
    // released where it was let go.
    TakeCarry(file, point);
    return Route(PointerUpEvent{ .Position = point, .Button = MouseButton::Left, .Modifiers = {} })
        == InputConsumed::Yes;
}

bool LevelWorkspace::TakesCarry(const ProjectFile& file) const
{
    // Not over a gesture that already holds the pointer, such as an open wheel.
    return MapMode->Content() == LevelContent::Views && Workspace->Interaction.Tools != nullptr && Router != nullptr
        && !Router->PointerCaptured() && file.Extension == ".sscene";
}

void LevelWorkspace::TakeCarry(const ProjectFile& file, Vec2d point)
{
    // A prefab carried in arms the Entity tool with it, as picking it does.
    Workspace->Resources.SetActive(AssetRef{ AssetType::Scene, file.AssetPath, AssetIdOf(file) });
    (void)Workspace->Interaction.Tools->Activate("place");
    (void)Route(PointerHandedEvent{ .Position = point, .Modifiers = {} });
}

bool LevelWorkspace::RevealProblem(const Problem& problem)
{
    return (Partition != nullptr && Partition->Reveal(problem.Location))
        || (Lighting != nullptr && Lighting->Reveal(problem.Location));
}

std::vector<WorkspaceResourceFacet> LevelWorkspace::Resources()
{
    return { HeldResourceFacet(*Workspace, Pictures) };
}

WorkspaceOperationFacet LevelWorkspace::Operation()
{
    return ToolOperation(Workspace->Interaction.Tools.get(), ToolParameters.get());
}

WorkspaceTransportFacet LevelWorkspace::Transport() const
{
    return CookControls != nullptr ? CookControls->Facet() : WorkspaceTransportFacet{};
}
