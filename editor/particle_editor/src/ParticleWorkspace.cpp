#include "ParticleWorkspace.h"

#include "authoring/ParticleEffectWorkbench.h"
#include "authoring/ParticleEmitterEdits.h"
#include "authoring/ParticleExplorers.h"
#include "authoring/ParticleLifeCurves.h"
#include "authoring/ParticlePreviewControls.h"
#include "authoring/ParticlePreviewMarks.h"
#include "authoring/ParticlePreviewSession.h"
#include "authoring/ParticleSubtypeAuthoring.h"
#include "render/ParticlePreviewRenderFeature.h"
#include "text/PathLeaf.h"

#include "actions/ActionOffer.h"
#include "data/DataArrayEdit.h"
#include "data/DataCreation.h"
#include "data/DataDocument.h"
#include "data/DataDocumentSheet.h"
#include "data/DataProperties.h"
#include "documents/DocumentSourceSet.h"
#include "presenters/ContentPicture.h"
#include "presenters/CurveLanes.h"
#include "problems/ProblemList.h"
#include "project/Project.h"
#include "render/RenderFeatureDetach.h"
#include "workspaces/WorkspaceWindow.h"

#include <app/DefaultRenderPipeline.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleService.h>
#include <particles/ParticleEffect.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <ui/UiService.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace
{
constexpr std::string_view kProblemSource = "particles";
constexpr std::string_view kEffectsExplorer = "particle_effects";
constexpr std::string_view kEmittersExplorer = "particle_emitters";
constexpr std::string_view kAddEmitter = "particles.emitter.add";
constexpr std::string_view kEmitterEarlier = "particles.emitter.earlier";
constexpr std::string_view kEmitterLater = "particles.emitter.later";
constexpr std::string_view kClose = "particles.close";
constexpr std::string_view kMarkWidth = "editor.particles.mark_width";
constexpr std::string_view kBackdrop = "editor.particles.backdrop";

constexpr float kCurveMargin = 12.0f;
constexpr float kCurveWidth = 300.0f;
constexpr float kCurveHeight = 228.0f;
// The least a framed effect spans, so a small burst is not filled edge to edge.
constexpr float kMinFrameRadius = 1.5f;
constexpr float kMaxFrameRadius = 12.0f;
} // namespace

ActionDefinition NewParticleEffectAction()
{
    return { .Id = "particles.new", .Label = "New Particle Effect", .Category = "File",
             .DefaultChords = { { SDLK_N, { .Ctrl = true } } } };
}

ParticleWorkspace::ParticleWorkspace(Engine& engine, const ProjectDescriptor& project, DocumentSourceSet& sources,
                                     DataDocumentStore& store, ProjectFileSteps* files, PromptQueue& prompts,
                                     ActionCatalog& catalog, ProblemList& problems,
                                     const DataSubtypeAuthoringSetup& authorings)
    : EngineRef(engine)
    , Sources(sources)
    , Problems(problems)
    , Prompts(prompts.MakeAsker())
{
    std::vector<std::filesystem::path> roots(project.ContentRoots.begin(), project.ContentRoots.end());
    Workbench = std::make_unique<ParticleEffectWorkbench>(store, std::move(roots));
    Sheet = std::make_unique<DataDocumentSheet>(Workbench->Documents, prompts, authorings, files);
    RegisterParticleSubtypeAuthoring(Authoring, ParticleCurveFields::InLanes);
    EmitterFields = std::make_unique<DataProperties>(
        Workbench->Documents, [this] { return Workbench->Effect(); }, &Authoring,
        [this] { return Workbench->SelectedEmitterPath(); });
    Curves = std::make_unique<ParticleLifeCurves>(*Workbench);
    KeyFields = std::make_unique<DataProperties>(
        Workbench->Documents, [this] { return Workbench->Effect(); }, &Authoring,
        [this] { return Curves->SelectedKeyPath(); });
    Player = std::make_unique<ParticlePreviewSession>(engine.Content().Assets(), engine.Logging(), store.RootProvider());
    Controls = std::make_unique<ParticlePreviewControls>(*Player);
    Readout = std::make_unique<ParticlePreviewReadout>(*Player);
    Creation = std::make_unique<DataCreation>(
        [] { return std::vector<std::string>{ "Burst of sparks" }; },
        [this](const std::string&, const std::string& path, std::string& error) {
            const JsonValue data = NewParticleEffectData();
            if (Workbench->Documents.Create(kParticleEffectType, path, error, &data) == nullptr)
                return false;
            Workbench->RefreshAssets();
            Workbench->FollowActive();
            Subject = CardSubject::Document;
            return true;
        });
    Stage = AttachRenderFeature(engine, std::make_unique<ParticlePreviewRenderFeature>(), "particle_preview");
    if (UiService* ui = engine.TryUi(); ui != nullptr && ui->IsReady())
    {
        Picture = std::make_unique<ContentPicture>(*ui, "particle_preview");
        Lanes = std::make_unique<CurveLanes>(*ui);
    }
    RegisterCVars();
    DefineActions(catalog);
    DefineExplorers(catalog);
    DefineTransport(catalog);
}

ParticleWorkspace::~ParticleWorkspace()
{
    Curves->Cancel();
    Sources.CancelEdits();
    Player.reset();
    Lanes.reset();
    DetachRenderFeature(EngineRef, Stage);
    Picture.reset();
    Problems.Clear(kProblemSource);
}

void ParticleWorkspace::RegisterCVars()
{
    ConsoleRegistry& registry = EngineRef.Console().Registry();
    const auto registerDouble = [&registry](std::string_view name, double fallback, double low, double high,
                                            const char* help) {
        (void)registry.RegisterCVar({ .Name = std::string(name),
                                      .Owner = "editor",
                                      .Type = CVarType::Double,
                                      .DefaultValue = fallback,
                                      .CurrentValue = fallback,
                                      .Flags = CVarFlags::Archive,
                                      .Help = help,
                                      .Source = { "editor" },
                                      .Min = low,
                                      .Max = high });
    };
    registerDouble(kMarkWidth, 1.5, 0.5, 8.0,
                   "Particle preview: width in pixels of the ground, spawn shapes, axes and bounds.");
    registerDouble(kBackdrop, 0.03, 0.0, 1.0,
                   "Particle preview: brightness of the backdrop the particles are seen against, linear.");
}

void ParticleWorkspace::DefineActions(ActionCatalog& catalog)
{
    const auto effect = [this] { return Workbench->Effect() != nullptr; };
    const auto selected = [this] { return Workbench->SelectedEmitter().has_value(); };
    OfferAction(catalog, ActionHandlers, NewParticleEffectAction(), { .Invoke = [this] {
                    Creation->Clear();
                    Subject = CardSubject::Creating;
                } });
    OfferAction(catalog, ActionHandlers, SaveAction(), { .Invoke = [this] {
                    Curves->Cancel();
                    if (const std::optional<DocumentRef> active = Sheet->ActiveRef())
                        (void)Sources.Save(*active);
                } });
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kClose), .Label = "Close", .Category = "File",
                  .DefaultChords = { { SDLK_W, { .Ctrl = true } } } },
                { .Invoke = [this] {
                     Interrupt();
                     Sheet->CloseActive();
                 },
                  .Enabled = [this] { return Workbench->Documents.Active() != nullptr; } });
    OfferAction(catalog, ActionHandlers, StepBackAction(), { .Invoke = [this] {
                    const bool held = Curves->IsDragging() || Workbench->IsEditing();
                    Interrupt();
                    if (held)
                        return;
                    if (!Curves->SelectedKeyPath().empty())
                        Curves->Deselect();
                    else
                        Workbench->SelectEmitter(std::nullopt);
                    Subject = CardSubject::Document;
                } });
    OfferAction(catalog, ActionHandlers, { .Id = std::string(kAddEmitter), .Label = "Add Emitter", .Category = "Edit" },
                { .Invoke = [this] { AddEmitter(); }, .Enabled = effect });
    OfferAction(catalog, ActionHandlers, DuplicateAction(), { .Invoke = [this] {
                    const std::optional<std::size_t> emitter = Workbench->SelectedEmitter();
                    if (!emitter)
                        return;
                    const EmitterEditResult result =
                        Workbench->EditEmitters([&](JsonValue& emitters, const DataFieldSchema& field) {
                            return DuplicateDataArrayElement(emitters, field, *emitter);
                        });
                    if (result == EmitterEditResult::Applied)
                        Workbench->SelectEmitter(*emitter + 1);
                    else
                        ReportRefusedEmitterEdit(result);
                },
                .Enabled = selected });
    OfferAction(catalog, ActionHandlers, DeleteAction(), { .Invoke = [this] {
                    const std::optional<std::size_t> emitter = Workbench->SelectedEmitter();
                    if (!emitter)
                        return;
                    const EmitterEditResult result =
                        Workbench->EditEmitters([&](JsonValue& emitters, const DataFieldSchema&) {
                            return DeleteDataArrayElement(emitters, *emitter);
                        });
                    if (result != EmitterEditResult::Applied)
                    {
                        ReportRefusedEmitterEdit(result);
                        return;
                    }
                    const JsonValue* data = Workbench->EffectData();
                    const std::size_t left = data != nullptr ? ParticleEmitterCount(*data) : 0;
                    Workbench->SelectEmitter(left == 0 ? std::nullopt
                                                       : std::optional<std::size_t>(std::min(*emitter, left - 1)));
                },
                .Enabled = selected });
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kEmitterEarlier), .Label = "Move Emitter Earlier", .Category = "Edit",
                  .DefaultChords = { { SDLK_UP, { .Alt = true } } } },
                { .Invoke = [this] { MoveSelectedEmitter(-1); }, .Enabled = selected });
    OfferAction(catalog, ActionHandlers,
                { .Id = std::string(kEmitterLater), .Label = "Move Emitter Later", .Category = "Edit",
                  .DefaultChords = { { SDLK_DOWN, { .Alt = true } } } },
                { .Invoke = [this] { MoveSelectedEmitter(1); }, .Enabled = selected });
    OfferAction(catalog, ActionHandlers, FrameAction(), { .Invoke = [this] { FrameEffect(); },
                                                          .Enabled = [this] { return Player->IsOpen(); } });
}

void ParticleWorkspace::DefineTransport(ActionCatalog& catalog)
{
    const auto offer = [&](std::string id, std::string label, std::vector<KeyChord> chords, ActionBinding handler) {
        OfferAction(catalog, ActionHandlers,
                    { .Id = std::move(id), .Label = std::move(label), .Category = "Timeline",
                      .DefaultChords = std::move(chords) },
                    std::move(handler));
    };
    const auto open = [this] { return Player->IsOpen(); };
    offer("timeline.play", "Play", { { SDLK_SPACE, {} } },
          { .Invoke = [this] { Player->IsPlaying() ? Player->Pause() : Player->Play(); },
            .Enabled = open,
            .Checked = [this] { return Player->IsPlaying(); } });
    offer("timeline.restart", "Restart", { { SDLK_HOME, {} } }, { .Invoke = [this] { Player->Restart(); }, .Enabled = open });
    offer("timeline.step_back", "Step Back", { { SDLK_COMMA, {} } },
          { .Invoke = [this] { Player->RunTo(Player->Now() > 0 ? Player->Now() - 1 : 0); }, .Enabled = open });
    offer("timeline.step_forward", "Step Forward", { { SDLK_PERIOD, {} } },
          { .Invoke = [this] {
                Player->Pause();
                Player->Step();
            },
            .Enabled = open });
    offer("timeline.slower", "Slower", { { SDLK_LEFTBRACKET, {} } },
          { .Invoke = [this] { (void)Player->SetSpeed(Player->Speed() * 0.5); }, .Enabled = open });
    offer("timeline.faster", "Faster", { { SDLK_RIGHTBRACKET, {} } },
          { .Invoke = [this] { (void)Player->SetSpeed(Player->Speed() * 2.0); }, .Enabled = open });
    offer("timeline.loop", "Loop", { { SDLK_L, {} } },
          { .Invoke = [this] { Player->SetLoop(!Player->Loops()); },
            .Enabled = open,
            .Checked = [this] { return Player->Loops(); } });
}

void ParticleWorkspace::DefineExplorers(ActionCatalog& catalog)
{
    ExplorerRows.Offer(catalog, ActionHandlers,
                       { .Id = std::string(kEffectsExplorer), .Title = "Effects", .Icon = IconId::Particles,
                         .Chords = { { SDLK_A, {} } },
                         .Explore =
                             [this](const ExplorerQuery& query) {
                                 const DataDocument* open = Workbench->Effect();
                                 ExplorerPage page = EffectOutline.Explore(
                                     ParticleEffectNodes(Workbench->Effects(),
                                                         open != nullptr ? open->VirtualPath() : std::string_view{}),
                                     query);
                                 page.Actions = { NewParticleEffectAction().Id };
                                 page.Empty = "No effect's name holds that.";
                                 return page;
                             },
                         .Choose = [this](std::string_view key, ExplorerChoice,
                                          std::size_t) { (void)OpenDocument(std::string(key)); } });
    ExplorerRows.Offer(
        catalog, ActionHandlers,
        { .Id = std::string(kEmittersExplorer), .Title = "Emitters", .Chords = { { SDLK_E, {} } },
          .Explore =
              [this](const ExplorerQuery& query) {
                  const JsonValue* data = Workbench->EffectData();
                  ExplorerPage page = EmitterOutline.Explore(
                      data != nullptr ? ParticleEmitterNodes(*data, Workbench->SelectedEmitter())
                                      : std::vector<OutlineNode>{},
                      query);
                  page.Actions = { std::string(kAddEmitter) };
                  page.Empty = data != nullptr ? "No emitter's name holds that." : "No effect is open.";
                  return page;
              },
          .Choose = [this](std::string_view key, ExplorerChoice choice, std::size_t) {
              const std::optional<std::size_t> emitter = ParticleEmitterOfNode(key);
              const JsonValue* data = Workbench->EffectData();
              if (!emitter || data == nullptr)
                  return;
              if (choice == ExplorerChoice::Mark)
              {
                  const bool enabled = IsParticleEmitterEnabled(*data, *emitter);
                  (void)Workbench->Edit([&](JsonValue& edited) {
                      return SetParticleEmitterEnabled(edited, *emitter, !enabled);
                  });
                  return;
              }
              Interrupt();
              Workbench->SelectEmitter(emitter);
              Subject = CardSubject::Document;
          } });
}

void ParticleWorkspace::AddEmitter()
{
    const std::optional<std::size_t> selected = Workbench->SelectedEmitter();
    std::size_t added = 0;
    const EmitterEditResult result = Workbench->EditEmitters([&](JsonValue& emitters, const DataFieldSchema& field) {
        added = selected ? *selected + 1 : (emitters.IsArray() ? emitters.AsArray().size() : 0);
        return InsertDataArrayElement(emitters, field, added, NewParticleEmitter());
    });
    if (result == EmitterEditResult::Applied)
        Workbench->SelectEmitter(added);
    else
        ReportRefusedEmitterEdit(result);
}

void ParticleWorkspace::ReportRefusedEmitterEdit(EmitterEditResult result)
{
    Sheet->SetError(EmitterEditRefusalText(result));
}

void ParticleWorkspace::MoveSelectedEmitter(int places)
{
    const std::optional<std::size_t> emitter = Workbench->SelectedEmitter();
    if (emitter)
        (void)Workbench->EditEmitters([&](JsonValue& emitters, const DataFieldSchema&) {
            return MoveDataArrayElement(emitters, *emitter, places);
        });
}

void ParticleWorkspace::SyncPreview()
{
    const DataDocument* effect = Workbench->Effect();
    if (effect == nullptr)
    {
        if (Previewed != nullptr)
            Player->Close();
        Previewed = nullptr;
        return;
    }
    const std::optional<std::size_t> solo = Controls->SoloSelected() ? Workbench->SelectedEmitter() : std::nullopt;
    if (solo != Player->Solo())
        Player->SetSolo(solo);
    if (effect == Previewed && effect->Revision() == PreviewedRevision)
        return;
    const bool opened = effect != Previewed;
    Previewed = effect;
    PreviewedRevision = effect->Revision();
    (void)Player->Show(effect->VirtualPath(), effect->Root());
    if (opened)
    {
        Framed = false;
        Player->Play();
    }
}

void ParticleWorkspace::PublishProblems()
{
    std::vector<Problem> problems = Sheet->Problems();
    if (const DataDocument* effect = Workbench->Effect(); effect != nullptr && !Player->Error().empty()
                                                          && effect->IsSemanticallyValid())
        problems.push_back({ .Severity = ProblemSeverity::Warning,
                             .Message = std::format("The preview cannot play it: {}", Player->Error()),
                             .Document = Workbench->Documents.RefOf(*effect) });
    std::string signature;
    for (const Problem& problem : problems)
        signature += problem.Message + problem.Location + "\n";
    if (signature == ProblemSignature)
        return;
    ProblemSignature = std::move(signature);
    Problems.Publish(kProblemSource, std::move(problems));
}

void ParticleWorkspace::Tick(FrameUpdateContext& ctx)
{
    (void)Workbench->Documents.Store().PushWaiting();
    PublishProblems();
    if (!Visible)
        return;
    Sheet->Update();
    SyncPreview();
    Player->Advance(ctx.WallDeltaSeconds);
    ShowStage();
    ShowCurves();
}

void ParticleWorkspace::FrameEffect()
{
    const Aabb3d bounds = Player->Bounds();
    if (bounds.IsValid())
    {
        Camera.Frame(bounds.Center(), std::clamp(bounds.HalfExtent().Magnitude(), kMinFrameRadius, kMaxFrameRadius));
        return;
    }
    float reach = kMinFrameRadius;
    if (const ParticleEffect* effect = Player->Compiled())
        for (const ParticleEmitterDefinition& emitter : effect->Emitters)
            reach = std::max(reach, emitter.Radius + emitter.Speed.Max * emitter.Lifetime.Max * 0.5f);
    reach = std::min(reach + Player->MotionExtent() * (Player->Motion() != ParticlePreviewMotion::Still), kMaxFrameRadius);
    Camera.Frame(Vec3d(0.0f, reach * 0.3f, 0.0f), reach);
}

void ParticleWorkspace::ShowStage()
{
    if (Picture == nullptr || Stage == nullptr)
        return;
    Picture->Place(ContentRect);
    if (!CanShowStage(ContentRect))
        return;
    Stage->Show(VkExtent2D{ static_cast<std::uint32_t>(ContentRect.Width()),
                            static_cast<std::uint32_t>(ContentRect.Height()) },
                Picture->Image());
    if (!Framed && Player->IsOpen())
    {
        FrameEffect();
        Framed = true;
    }
    const ConsoleRegistry& console = EngineRef.Console().Registry();
    const CameraRenderData camera = Camera.BuildRenderData(ContentRect.Width() / ContentRect.Height());
    const double budget = ReadCVarDouble(&console, "render.particles.max_instances",
                                         static_cast<double>(kDefaultParticleInstanceBudget));
    const double meshBudget = ReadCVarDouble(&console, "render.particles.max_mesh_instances",
                                             static_cast<double>(kDefaultParticleMeshInstanceBudget));
    const StaticMeshCache* meshes = EngineRef.Content().Assets().StaticMeshes.get();
    const auto meshInstances = static_cast<std::uint32_t>(std::max(meshBudget, 0.0));
    Extractor.Extract(Player->Runtime(), camera, EngineRef.Content().Assets().Textures.get(),
                      static_cast<std::uint32_t>(std::max(budget, 0.0)), Stage->Particles(),
                      meshes != nullptr ? ParticleMeshSourceOf(*meshes, meshInstances)
                                        : ParticleMeshSource{ .Find = {}, .Get = {}, .Budget = meshInstances });
    Stage->SetCamera(camera);
    Stage->SetBackdrop(static_cast<float>(ReadCVarDouble(&console, kBackdrop, 0.03)));
    ParticlePreviewMarkSettings marks = Controls->Marks();
    marks.Emitter = Workbench->SelectedEmitter();
    marks.WidthPx = static_cast<float>(ReadCVarDouble(&console, kMarkWidth, 1.5));
    const ParticleEffect* effect = Player->Compiled();
    Stage->SetMarks(effect != nullptr ? ParticlePreviewMarks(*effect, Player->Frame(), Player->Bounds(), marks)
                                      : std::vector<EditorLineSegment>{});
}

Rect2d ParticleWorkspace::CurveArea() const
{
    return Rect2d(ContentRect.Position + Vec2d(kCurveMargin, kCurveMargin),
                  Vec2d(std::min(kCurveWidth, std::max(0.0f, ContentRect.Width() - 2.0f * kCurveMargin)),
                        std::min(kCurveHeight, std::max(0.0f, ContentRect.Height() - 2.0f * kCurveMargin))));
}

void ParticleWorkspace::ShowCurves()
{
    Curves->Place(CurveArea());
    if (Lanes == nullptr)
        return;
    const std::vector<CurveLaneView> views = Curves->Views();
    if (views.empty())
        Lanes->Hide();
    else
        Lanes->Show(views);
}

void ParticleWorkspace::Interrupt()
{
    Curves->Cancel();
    Sources.CancelEdits();
    Orbit.Cancel();
}

void ParticleWorkspace::SetVisible(bool visible)
{
    Visible = visible;
    if (Picture != nullptr)
        Picture->SetShown(visible);
    if (Lanes != nullptr && !visible)
        Lanes->Hide();
    if (!visible)
        Interrupt();
}

void ParticleWorkspace::MoveTo(const WorkspaceWindow& window)
{
    if (Picture != nullptr)
        Picture->MoveTo(window.Content);
    if (Lanes != nullptr)
        Lanes->MoveTo(window.Content);
}

void ParticleWorkspace::HandlePlatformEvent(PlatformEventContext& ctx)
{
    const SDL_Event& event = ctx.Event;
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
    {
        Interrupt();
        return;
    }
    if (ctx.Handled)
        return;
    switch (event.type)
    {
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    {
        const Vec2d point(event.button.x, event.button.y);
        if (!ContentRect.Contains(point))
            break;
        if (Curves->Contains(point))
        {
            if (event.button.button == SDL_BUTTON_RIGHT)
                (void)Curves->Remove(point);
            else if (event.button.button == SDL_BUTTON_LEFT && event.button.clicks >= 2)
                (void)Curves->Insert(point);
            else if (event.button.button == SDL_BUTTON_LEFT)
                (void)Curves->Press(point);
            ctx.Handled = true;
        }
        else if (event.button.button == SDL_BUTTON_LEFT && Stage != nullptr)
        {
            Orbit.Press(point);
            ctx.Handled = true;
        }
        break;
    }
    case SDL_EVENT_MOUSE_MOTION:
        if (Curves->IsDragging())
        {
            Curves->Drag(Vec2d(event.motion.x, event.motion.y));
            ctx.Handled = true;
        }
        else if (const std::optional<StageOrbitDrag::Turn> turn =
                     Orbit.Move(Vec2d(event.motion.x, event.motion.y), Vec2d(event.motion.xrel, event.motion.yrel)))
        {
            Camera.Orbit(turn->Yaw, turn->Pitch);
            ctx.Handled = true;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button != SDL_BUTTON_LEFT)
            break;
        if (Curves->IsDragging())
        {
            Curves->Release();
            ctx.Handled = true;
        }
        else if (Orbit.IsHeld())
        {
            (void)Orbit.Release();
            ctx.Handled = true;
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (ContentRect.Contains(Vec2d(event.wheel.mouse_x, event.wheel.mouse_y)))
        {
            Camera.Zoom(event.wheel.y);
            ctx.Handled = true;
        }
        break;
    default:
        break;
    }
}

bool ParticleWorkspace::ClaimPlatformEvent(PlatformEventContext& ctx)
{
    return Sheet->ClaimPlatformEvent(ctx.Event);
}

bool ParticleWorkspace::OwnsDocument(const DocumentRef& document) const
{
    return Sheet->Owns(document);
}

void ParticleWorkspace::RevealDocument(const DocumentRef& document)
{
    ShowDocument(document.Key);
}

WorkspaceDocumentFacet ParticleWorkspace::Document() const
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

void ParticleWorkspace::ShowDocument(std::string_view key)
{
    Interrupt();
    if (!Sheet->Show(key))
        return;
    Subject = CardSubject::Document;
    Workbench->FollowActive();
}

bool ParticleWorkspace::OpenAsset(const ProjectFile& file)
{
    return OpenDocument(file.AssetPath);
}

bool ParticleWorkspace::OpenDocument(const std::string& path)
{
    Interrupt();
    if (!Sheet->Open(path))
        return false;
    Workbench->FollowActive();
    Subject = CardSubject::Document;
    return true;
}

bool ParticleWorkspace::RevealProblem(const Problem& problem)
{
    if (!problem.Document || !OwnsDocument(*problem.Document))
        return false;
    ShowDocument(problem.Document->Key);
    Sheet->Reveal(problem.Document->Key, problem.Location);
    const JsonValue* data = Workbench->EffectData();
    for (std::size_t index = 0; data != nullptr && index < ParticleEmitterCount(*data); ++index)
    {
        const std::string path = ParticleEmitterPath(index);
        if (problem.Location == path || problem.Location.starts_with(path + "."))
            Workbench->SelectEmitter(index);
    }
    return true;
}

std::vector<WorkspaceResourceFacet> ParticleWorkspace::Resources()
{
    const DataDocument* open = Workbench->Effect();
    return { { .Role = "Effect", .Primary = true, .Explorer = std::string(kEffectsExplorer),
               .Active = { .Label = open != nullptr ? std::string(PathLeaf(open->VirtualPath())) : std::string{} } } };
}

WorkspaceSelectionFacet ParticleWorkspace::Selection()
{
    if (Subject == CardSubject::Creating)
        return { .Title = "New Particle Effect", .Sections = { { .Heading = {}, .Source = Creation.get() } } };
    const DataDocument* document = Workbench->Effect();
    if (document == nullptr)
        return {};
    // The card is what is edited; how the preview plays is looked at closely, in the details.
    const std::vector<PropertySection> details{ { .Heading = "Preview", .Source = Controls.get() },
                                                { .Heading = "Preview now", .Source = Readout.get() } };
    const JsonValue* data = document->Data();
    if (const std::optional<std::size_t> emitter = Workbench->SelectedEmitter(); emitter && data != nullptr)
    {
        std::vector<PropertySection> sections{ { .Heading = {}, .Source = EmitterFields.get() } };
        if (!Curves->SelectedKeyPath().empty())
            sections.insert(sections.begin(), { .Heading = "Curve key", .Source = KeyFields.get() });
        return { .Title = ParticleEmitterLabel(*data, *emitter),
                 .Revision = static_cast<std::uint64_t>(*emitter) + 1,
                 .Subtitle = std::string(PathLeaf(document->VirtualPath())),
                 .TitleProperty = { EmitterFields.get(), ParticleEmitterPath(*emitter) + ".name" },
                 .Sections = std::move(sections),
                 .Details = details,
                 .Focus = Sheet->RevealedField() };
    }
    return { .Title = std::string(PathLeaf(document->VirtualPath())),
             .Sections = Sheet->Sections(),
             .Details = details,
             .Focus = Sheet->RevealedField() };
}

WorkspaceTimelineFacet ParticleWorkspace::Facet()
{
    WorkspaceTimelineFacet facet;
    if (!Player->IsOpen())
        return facet;
    facet.Clock = "Preview";
    const double now = Player->Seconds();
    const double span = static_cast<double>(ParticlePreviewSession::kMaxReplayTicks) / ParticlePreviewSession::kTickRate;
    facet.Start = std::max(0.0, std::floor(now / span) * span);
    facet.End = facet.Start + std::max(5.0, std::min(span, std::ceil(now - facet.Start + 1.0)));
    facet.Time = now;
    facet.Playing = Player->IsPlaying();
    const ParticlePreviewTick last = Player->History().empty() ? ParticlePreviewTick{} : Player->History().back();
    facet.Readout = std::format("{} live \xC2\xB7 {:.0f} \xC2\xB5s", last.Live, last.SimulateMicroseconds);
    TimelineLane live{ .Label = "Live" };
    const ParticlePreviewSession::Tick first = Player->Now() + 1 - std::min<ParticlePreviewSession::Tick>(
                                                                   Player->Now() + 1, Player->History().size());
    for (std::size_t index = 0; index < Player->History().size(); ++index)
        live.Samples.push_back({ static_cast<double>(first + index) / ParticlePreviewSession::kTickRate,
                                 static_cast<double>(Player->History()[index].Live) });
    facet.Lanes.push_back(std::move(live));
    if (const ParticleEffect* effect = Player->Compiled())
        for (std::size_t emitter = 0; emitter < effect->Emitters.size(); ++emitter)
            for (std::size_t burst = 0; burst < effect->Emitters[emitter].Bursts.size(); ++burst)
                facet.Marks.push_back({ .Key = std::format("burst.{}.{}", emitter, burst),
                                        .Time = effect->Emitters[emitter].Delay + effect->Emitters[emitter].Bursts[burst].Time,
                                        .Label = "burst",
                                        .Shape = TimelineMarkShape::Diamond });
    return facet;
}

void ParticleWorkspace::Scrub(double time, TimelineDrag drag)
{
    if (drag == TimelineDrag::Cancel)
        return;
    Player->Pause();
    Player->RunTo(static_cast<ParticlePreviewSession::Tick>(
        std::max(0.0, std::round(time * ParticlePreviewSession::kTickRate))));
}
