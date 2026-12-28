#include "EditorRenderFeature.h"

#include "brush/BrushEvaluation.h"
#include "brush/BrushWorkCounters.h"

#include "PreviewBuffer.h"

#include "document/placement/PlacementSession.h"
#include "document/EditorDocument.h"
#include "document/FocusPresentation.h"
#include "document/EditorScene.h"
#include "document/WorldDocument.h"

#include "EditorTheme.h"
#include "viewport/ViewportLayout.h"
#include "viewport/WorldViewSettings.h"
#include "viewport/ViewportShading.h"

#include <app/EngineConsoleBuiltins.h>
#include "BrushBakeGpu.h"
#include "SceneSourceStage.h"
#include "render/SceneThenDisplay.h"

#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/OutlineMaskTargets.h>
#include <render/StaticMeshComponent.h>
#include <render/outline/OutlineFrame.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include "render/TargetImagePublish.h"
#include "viewport/ViewClock.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/CVarRead.h>

#include <algorithm>
#include <limits>
#include <core/console/ConsoleTypes.h>
#include <render/CameraProjection.h>
#include <render/RenderLightCVars.h>
#include <render/feature/SkyRenderFeature.h>
#include <render/ViewScratchNeeds.h>
#include <world/registry/Registry.h>

#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <render/GamePresentationLayer.h>

#include <optional>
#include <variant>
#include <vector>

namespace
{
constexpr OutlineStyleId kSelectionOutlineStyle{ 1 };

constexpr std::string_view kCullBackfaces = "editor.cull_backfaces";
constexpr std::string_view kBloomEnable = "editor.bloom.enable";
constexpr std::string_view kPreviewPost = "editor.preview.post";
// The interactive limit on pieces one brush's modifier stack may evaluate to.
// Preview only: the cook uses the compile-time hard limit, so this never
// changes whether a level cooks.
constexpr std::string_view kPieceBudget = "editor.brush.preview_piece_budget";
constexpr std::int64_t kPieceBudgetDefault = 4096;
// The same for a Subtract cut, in triangles of the brush and its cutters.
constexpr std::string_view kCutBudget = "editor.brush.preview_cut_budget";
constexpr std::int64_t kCutBudgetDefault = 32768;
// How many prefabs recently in hand stay prepared for the placement ghost, so
// switching back costs nothing.
constexpr std::string_view kPreparedPrefabs = "editor.placement.prepared_prefabs";
constexpr std::int64_t kPreparedPrefabsDefault = 4;

struct LookKnob
{
    std::string_view Name;
    float Default;
    std::string_view Help;
};
constexpr LookKnob kGridCellPx{ "editor.grid.cell_px", 3.0f,
                                "Editor grid: target on-screen cell size in px (density; larger = sparser)." };
constexpr LookKnob kGridOpacity{ "editor.grid.opacity", 0.6f, "Editor grid: line opacity 0..1 (larger = bolder)." };
constexpr LookKnob kGridBrightness{ "editor.grid.brightness", 0.62f,
                                    "Editor grid: line brightness 0..1 (gray level)." };
constexpr LookKnob kGridFadeStart{ "editor.grid.fade_start", -0.3f,
                                   "Editor grid: fade start as a signed fraction of reach; negative fades gradually "
                                   "from near the camera (~ -0.3 is a good global falloff)." };
constexpr LookKnob kBloomThreshold{ "editor.bloom.threshold", 1.0f,
                                    "Editor bloom: per-channel HDR threshold; only color above this glows." };
constexpr LookKnob kBloomIntensity{ "editor.bloom.intensity", 1.0f, "Editor bloom: additive strength of the glow." };
constexpr LookKnob kBloomRadius{ "editor.bloom.radius", 2.0f,
                                 "Editor bloom: blur spread (larger = wider, softer glow)." };
constexpr LookKnob kLookKnobs[] = { kGridCellPx,      kGridOpacity,     kGridBrightness, kGridFadeStart,
                                    kBloomThreshold, kBloomIntensity, kBloomRadius };

float ReadLookKnob(const ConsoleRegistry* console, const LookKnob& knob)
{
    return ReadCVarFloat(console, knob.Name, knob.Default);
}
} // namespace

void EditorRenderFeature::RegisterCVars(ConsoleRegistry& console)
{
    // Every editor setting is archived, owned and sourced by the editor.
    const auto archived = [&](std::string_view name, CVarType type, CVarValue value, std::string_view help) {
        console.RegisterCVar({ .Name = std::string(name),
                               .Owner = "editor",
                               .Type = type,
                               .DefaultValue = value,
                               .CurrentValue = value,
                               .Flags = CVarFlags::Archive,
                               .Help = std::string(help),
                               .Source = { "editor" } });
    };
    archived(kCullBackfaces, CVarType::Bool, true, "Backface-cull the editor solid viewport to match play mode.");
    archived(kBloomEnable, CVarType::Bool, true, "Editor: enable the selection bloom/glow pass.");
    archived(kPreviewPost, CVarType::Bool, true,
             "Editor: show the game's post effects, as the scene's settings resolve, in perspective views.");
    archived(kPieceBudget, CVarType::Int, kPieceBudgetDefault,
             "Editor: max pieces a brush's modifier stack evaluates to in the viewport preview.");
    archived(kCutBudget, CVarType::Int, kCutBudgetDefault,
             "Editor: max triangles (a brush and the cutters reaching it) one Subtract cut takes in the viewport "
             "preview.");
    for (const LookKnob& knob : kLookKnobs)
        archived(knob.Name, CVarType::Double, static_cast<double>(knob.Default), knob.Help);
    archived(kPreparedPrefabs, CVarType::Int, kPreparedPrefabsDefault,
             "Editor: prefabs kept prepared for the placement ghost.");
}

// Placed meshes gain a highlight here; brushes keep their wireframe, which the
// selection renderer draws.
void EditorRenderFeature::BuildSelectionOutlines()
{
    SelectionOutlines.Reset();
    const ::World& world = World.FocusDocument().GetScene().GetRegistry().Components;
    for (const SelectableRef& ref : SelectionRef.GetSelection())
    {
        if (!ref.IsEntity() || !world.IsAlive(ref.Entity))
            continue;
        const bool isMesh = world.TryGet<StaticMeshComponent>(ref.Entity) != nullptr
            || world.TryGet<SkinnedMeshComponent>(ref.Entity) != nullptr;
        if (isMesh)
            SelectionOutlines.StyleOf.emplace(ref.Entity, kSelectionOutlineStyle);
    }
    if (SelectionOutlines.IsEmpty())
        return;
    // EditorTheme is a linear palette -- the same colour draws the zone bounds and the
    // rest of the selection chrome -- so it goes in as the linear colour it already is.
    SelectionOutlines.Styles[kSelectionOutlineStyle.Slot] =
        OutlineStyleEntry{ .LinearColor = Vec<3>(EditorTheme::Selection.X, EditorTheme::Selection.Y, EditorTheme::Selection.Z),
                           .WidthPixels = 2.0f, .Priority = 0 };
    SelectionOutlines.MaxWidthPixels = 2.0f;
}

// Context zones build their own queues so they render real materials.
void EditorRenderFeature::BuildContextZones(const BrushEvaluationPolicy& previewPolicy)
{
    std::erase_if(ContextBuilders, [&](const auto& entry)
                  { return !World.IsZoneOpen(ZoneId{ entry.first }); });
    EditorDocument& focusDocument = World.FocusDocument();
    ContextLights.AmbientSky = Vec<3>(1.0f, 1.0f, 1.0f);
    ContextLights.AmbientGround = Vec<3>(1.0f, 1.0f, 1.0f);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    ContextLights.DebugView = WorldView.DebugViewMode;
#endif
    World.VisitOpenZones(
        [&](ZoneId zone, EditorDocument& document, const ZoneViewState& view)
        {
            if (&document == &focusDocument || !view.VisibleInEditor)
                return;
            auto& builder = ContextBuilders[zone.Value];
            if (builder == nullptr)
                builder = std::make_unique<SceneRenderQueueBuilder>(
                    RuntimeAssetsRef->Assets, BrushBakes, *RuntimeAssetsRef->StaticMeshes,
                    RuntimeAssetsRef->Materials, RuntimeAssetsRef->MaterialSets,
                    *LoggingRef, nullptr,
                    RuntimeAssetsRef->SkinnedMeshes.get());
            document.GetScene().SetInteractiveEvaluationPolicy(previewPolicy);
            document.GetScene().RefreshDerivedTransforms();
            builder->Build(document);
        });
}

void EditorRenderFeature::SweepBrushBakes()
{
    // Residency follows the open documents and their stores, never
    // visibility: an invisible zone or a hidden brush keeps its meshes.
    std::vector<std::pair<RegistryId, const EditorScene*>> open;
    const auto add = [&](const EditorDocument& document)
    {
        const EditorScene& scene = document.GetScene();
        for (const auto& [id, known] : open)
            if (id == scene.GetRegistry().Id)
                return;
        open.emplace_back(scene.GetRegistry().Id, &scene);
    };
    add(World.FocusDocument());
    World.VisitOpenZones([&](ZoneId, EditorDocument& document, const ZoneViewState&)
                         { add(document); });
    std::vector<RegistryId> registries;
    registries.reserve(open.size());
    for (const auto& [id, scene] : open)
        registries.push_back(id);
    BrushBakes.Sweep(registries, [&](const BrushBakeKey& key)
    {
        for (const auto& [id, scene] : open)
            if (id == key.Registry)
                return key.Owner.IsValid() ? BrushBakeKeyOf(*scene, key.Owner) == key
                                           : scene->GetBrushMeshStore().FindRecord(key.Brush) != nullptr;
        return false;
    });
}

EditorRenderFeature::EditorRenderFeature(ViewportLayout& viewportLayout,
                                         WorldDocument& world,
                                         EditorAffordanceService& affordances,
                                         SelectionService& selection,
                                         MeshEditService& meshEdit,
                                         const EditorOverlayState& overlay,
                                         PreviewBuffer& preview,
                                         const PlacementSession& placement,
                                         std::function<const ManipulatorSession*()> session,
                                         const GridSettings& grid,
                                         WorldViewSettings& worldView,
                                         LoggingProvider& logging,
                                         const ConsoleRegistry& console,
                                         AssetSystem* assets,
                                         const AssetRegistry* catalog,
                                         RuntimeAssets* runtimeAssets)
    : World(world)
    , Session(std::move(session))
    , Layout(viewportLayout)
    , GridCfg(grid)
    , WorldView(worldView)
    , BrushSolid(Solid)
    , BrushBakes(runtimeAssets != nullptr ? MakeBrushBakeGpu(*runtimeAssets) : BrushBakeCache::Gpu{})
    , Meshes(Solid, logging, assets, catalog)
    , Placement(placement)
    , SelectionRef(selection)
    , Wireframe(selection, overlay, Lines)
    , Visuals(Lines)
    , Highlight(selection, meshEdit, overlay, WideLines, Fills)
    , BrushFills(Fills)
    , Volumes(InstancedFill, InstancedLines)
    , ZoneBounds(WideLines)
    , ZoneGraph(WideLines)
    , LightingVolumes(selection, WideLines, Lines)
    , Affordances(affordances, WideLines, Fills)
    , Annotations(overlay, WideLines)
    , Preview(preview, Lines)
    , Console(&console)
{
    BodyRenderers[static_cast<std::size_t>(ViewportShading::Wireframe)] = &Wireframe;
    BodyRenderers[static_cast<std::size_t>(ViewportShading::Solid)] = &BrushSolid;

    // Real-material WYSIWYG path when an asset environment is present (the editor
    // always has one): the builder's queues draw the solid scene (SceneDrawsFor) in
    // place of the checkered BrushSolid and Meshes.
    RuntimeAssetsRef = runtimeAssets;
    LoggingRef = &logging;
    if (runtimeAssets != nullptr)
    {
        MeshCache = runtimeAssets->StaticMeshes.get();
        SkinnedMeshCacheRef = runtimeAssets->SkinnedMeshes.get();
        MaterialStore = &runtimeAssets->Materials;
        QueueBuilder.emplace(runtimeAssets->Assets, BrushBakes, *runtimeAssets->StaticMeshes,
                             runtimeAssets->Materials, runtimeAssets->MaterialSets,
                             logging, runtimeAssets->Textures.get(),
                             runtimeAssets->SkinnedMeshes.get());
        SceneWire.emplace(selection, overlay, *QueueBuilder, InstancedLines);
        Highlight.SetInstancing(&QueueBuilder->BrushDraws(), &InstancedLines, &InstancedFill);
        MaterialPath = true;
        BodyRenderers[static_cast<std::size_t>(ViewportShading::Wireframe)] = &*SceneWire;
    }
}

bool EditorRenderFeature::Setup(const RenderFeatureServices& featureServices)
{
    const RendererServices& services = *featureServices.Backend;
    Services = services;
    Log = services.Logging ? &services.Logging->GetLogger<EditorRenderFeature>() : nullptr;
    Backdrop.Setup(services);
    Sky.Setup(services);
    if (!Output.Setup(services))
        return false;
    SelectionStyleImage.Setup(services);
    (void)SelectionTiles.Setup(services);
    Grid.Setup(services);
    Solid.Setup(services);
    if (!Lighting->Setup(services))
    {
        if (Log != nullptr)
            Log->Warn("Lighting bindings failed to set up; forward pass disabled");
    }
    else
    {
        if (!Lighting->CreateAtlas() && Log != nullptr)
            Log->Warn("Spot shadow atlas creation failed; viewport shadows disabled");
        if (!Lighting->CreateCubePool() && Log != nullptr)
            Log->Warn("Point shadow cube pool creation failed; viewport shadows disabled");
        ShadowPass.Setup(services, *Lighting);
    }
    // After ShadowPass, which creates the set-2 layout this reads. The frame-UBO
    // range no longer depends on the order: each pass declares the block it
    // needs and the descriptor cache keeps the largest.
    Forward.Setup(services, *Lighting);
    Lines.Setup(services, ColoredVertexConfig(VK_PRIMITIVE_TOPOLOGY_LINE_LIST));
    InstancedLines.Setup(services);
    InstancedFill.Setup(services);
    WideLines.Setup(services);
    Fills.Setup(services);
    Targets.Setup(services);
    if (!PostEffects.Setup(services) && Log != nullptr)
        Log->Warn("Viewport post effects failed to set up; views show no bloom");
    // After Targets, whose views the studio draws into.
    if (MaterialPath && RuntimeAssetsRef != nullptr)
    {
        Studio.emplace(Targets, Forward, Sky, Output, *RuntimeAssetsRef->StaticMeshes,
                       RuntimeAssetsRef->Materials,
                       RuntimeAssetsRef->SkinnedMeshes.get());
        Thumbnails.emplace(*Studio, *RuntimeAssetsRef,
                           *RuntimeAssetsRef->StaticMeshes, *LoggingRef);
        Ghost.emplace(RuntimeAssetsRef, *LoggingRef);
        Drafts.emplace(RuntimeAssetsRef, *LoggingRef);
        Reflections.emplace(SceneReflections::DrawnWith{ .Sky = Sky,
                                                         .Forward = Forward,
                                                         .Meshes = *RuntimeAssetsRef->StaticMeshes,
                                                         .Materials = RuntimeAssetsRef->Materials },
                            [this](std::uint64_t alignment) { return ScratchOfTheViews(alignment); }, Lighting);
        if (!Reflections->Setup(featureServices))
            return false;
    }
    (void)Bloom.Setup(services);
    Composition.Setup(services.Logging);
    ShadowAtlasReady = Composition.DeclarePoint("ShadowAtlasReady");
    RoomsPictured = Composition.DeclarePoint("RoomsPictured");
    if (Log != nullptr)
        Log->Info("EditorRenderFeature setup complete");
    // Each viewport renderer degrades on its own (a failed lighting set
    // disables the forward pass, not the viewport), so the feature itself is
    // usable whenever it got this far.
    return true;
}

void EditorRenderFeature::OnDraw(const RenderFrame& renderFrame)
{
    const FrameContext& frame = *renderFrame.Backend;
    if (!LoggedFirstDraw && Log != nullptr)
    {
        Log->Info("EditorRenderFeature drawing");
        LoggedFirstDraw = true;
    }

    // Match play-mode backface culling by default; the cvar lets you draw both sides to
    // diagnose inverted/missing-winding geometry. Missing cvar falls back to culling.
    Solid.SetCullBackfaces(ReadCVarBool(Console, kCullBackfaces, true));

    GridStyleCache.CellPx = ReadLookKnob(Console, kGridCellPx);
    GridStyleCache.Opacity = ReadLookKnob(Console, kGridOpacity);
    GridStyleCache.Brightness = ReadLookKnob(Console, kGridBrightness);
    GridStyleCache.FadeStart = ReadLookKnob(Console, kGridFadeStart);

    BloomEnabled = ReadCVarBool(Console, kBloomEnable, true);
    PreviewPost = ReadCVarBool(Console, kPreviewPost, true);
    PreviewSettings = FocusPresentation(World, GamePresentation != nullptr ? GamePresentation->Get() : nullptr);
    BloomParamsCache.Threshold = ReadLookKnob(Console, kBloomThreshold);
    BloomParamsCache.Intensity = ReadLookKnob(Console, kBloomIntensity);
    BloomParamsCache.Radius = ReadLookKnob(Console, kBloomRadius);

    Targets.BeginFrame(frame.FrameInFlightIndex);
    if (Thumbnails)
        Thumbnails->BeginFrame();
    Highlight.BeginFrame();
    Composition.Clear();
    // Last frame's brush work tally, kept for the console readout; the
    // counters start over for this frame.
    (void)BrushWorkCounters::TakeFrame();

    // Nothing on screen -- the workspace is hidden, or its viewports are
    // docked away -- costs no queue, shadow, or view work.
    const bool viewportShown = std::ranges::any_of(Layout.All(), [this](const auto& viewport) {
        return viewport != nullptr && Targets.WasDisplayed(viewport->Id);
    });
    if (!viewportShown && !(Thumbnails && Thumbnails->HasPendingWork()))
    {
        LiveViewports.clear();
        ViewSlots.clear();
        PublishViewImages();
        PruneViewportTargets(frame);
        return;
    }

    // Build the scene draw queues once per frame; the per-viewport camera is applied at
    // draw time, so every viewport reuses the same brush + placed-mesh queues. Brush
    // meshes upload only when a distinct mesh's content is new to the bake cache.
    if (MaterialPath)
    {
        // Stamp the live render.* tunables before Build: the shadow-view
        // gather multiplies in ShadowSoftness, so it must be current when the
        // lights are packed. Reset() inside Build preserves these fields.
        RenderLightSet& lights = QueueBuilder->Lights();
        ApplyRendererCVars(Console, lights);
        OutputTransformParams authored;
        ApplyOutputTransformCVars(Console, authored);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        // The one tunable the shared reader leaves alone: the editor selects it
        // from its view menu rather than from render.debug.view.
        lights.DebugView = WorldView.DebugViewMode;
        ViewOutput = OutputTransformForView(authored, WorldView.DebugViewMode);
#else
        ViewOutput = authored;
#endif

        // Derived world transforms are refreshed here, immediately before the
        // queues that read them. This feature is ordered after the UI feature,
        // so every panel, tool, and gizmo has already made its edits for the
        // frame; refreshing any earlier would render a parented entity a frame
        // behind whatever moved it.
        const auto budget = [&](std::string_view name, std::int64_t fallback) {
            return static_cast<std::uint32_t>(std::clamp<std::int64_t>(ReadCVarInt(Console, name, fallback), 1,
                                                                       std::numeric_limits<std::uint32_t>::max()));
        };
        const BrushEvaluationPolicy previewPolicy = BrushEvaluationPolicy::Interactive(
            budget(kPieceBudget, kPieceBudgetDefault), budget(kCutBudget, kCutBudgetDefault));
        World.FocusDocument().GetScene().SetInteractiveEvaluationPolicy(previewPolicy);
        World.FocusDocument().GetScene().RefreshDerivedTransforms();
        BuildSelectionOutlines();
        QueueBuilder->Build(World.FocusDocument(), SelectionOutlines.IsEmpty() ? nullptr : &SelectionOutlines,
                            Placement.Pending());
        SelectionOutlines.Finish(Mat4::Identity());
        if (Ghost)
        {
            // Resolved through the focus document's own roots, so the ghost
            // places what the document would.
            Ghost->SetContentRoots(World.FocusDocument().ContentRoots());
            Ghost->Update(Placement, previewPolicy,
                          static_cast<std::size_t>(std::max<std::int64_t>(
                              1, ReadCVarInt(Console, kPreparedPrefabs, kPreparedPrefabsDefault))));
        }

        if (Drafts)
        {
            const ShownDraft shown = DraftSource ? DraftSource() : ShownDraft{};
            Drafts->Update(shown.Draft, shown.Base, previewPolicy);
        }

        BuildContextZones(previewPolicy);
        SweepBrushBakes();
        // Arbitrating and recording the focus scene's shadow atlas is one
        // frame's work that every Solid viewport then samples, so it is
        // declared as work the views wait on rather than called first and
        // documented as such.
        if (Thumbnails)
            Composition.AddWork({
                .Name = "scene_thumbnails",
                .Record = { [](void* self, const RenderFrame& context)
                            { static_cast<EditorRenderFeature*>(self)
                                  ->Thumbnails->RenderPending(*context.Backend); },
                            this },
            });
        Composition.AddWork({
            .Name = "shadow_residency",
            .Record = { [](void* self, const RenderFrame& context)
                        { static_cast<EditorRenderFeature*>(self)->UpdateShadowResidency(*context.Backend); },
                        this },
            .Produces = ShadowAtlasReady,
        });
        Composition.AddWork({
            .Name = "reflections",
            .Record = { [](void* self, const RenderFrame& context)
                        { static_cast<EditorRenderFeature*>(self)->DrawReflections(context); },
                        this },
            .Produces = RoomsPictured,
            .DependsOn = { &ShadowAtlasReady, 1 },
        });
    }

    // Every viewport the UI showed last frame; the rest have their targets
    // pruned below and rebuilt when their panel shows them again.
    ViewSlots.clear();
    LiveViewports.clear();
    for (const auto& viewport : Layout.All())
    {
        if (viewport == nullptr || !Targets.WasDisplayed(viewport->Id))
            continue;
        LiveViewports.push_back(viewport->Id);
        if (std::optional<ViewportTargetCache::RenderView> target =
                Targets.AcquireForRender(viewport->Id))
            ViewSlots.push_back({ .Viewport = &*viewport, .Target = *target });
    }

    // Without the material path there is no such work to wait on, and a view
    // that waited on a point nobody produced would be skipped outright.
    const DependencyPointId lightingDependencies[] = { ShadowAtlasReady, RoomsPictured };
    const std::span<const DependencyPointId> viewDependsOn =
        MaterialPath ? std::span<const DependencyPointId>(lightingDependencies)
                     : std::span<const DependencyPointId>{};

    // Separate loop on purpose: a declared view holds a pointer into ViewSlots,
    // and pushing to it above would move the ones already declared.
    const double viewSeconds = EditorViewSeconds();
    for (ViewSlot& slot : ViewSlots)
    {
        // Built once here rather than by each renderer inside the view: same
        // camera, same frame, one construction.
        slot.Camera = slot.Viewport->CameraForExtent(slot.Target.Display.Extent.width, slot.Target.Display.Extent.height);
        slot.Camera.TimeSeconds = viewSeconds;
        Composition.AddView({
            .View = { .Name = "viewport", .Target = slot.Target.Display.Id, .Camera = slot.Camera, .User = &slot },
            .Record = { [](void* self, const RenderFrame& context, const FrameView& view)
                        { static_cast<EditorRenderFeature*>(self)->RecordViewportView(*context.Backend, view); },
                        this },
            .DependsOn = viewDependsOn,
        });
    }

    Composition.Execute(renderFrame);
    PublishViewImages();
    PruneViewportTargets(frame);
}

void EditorRenderFeature::PublishViewImages()
{
    if (Services.UiTextures == nullptr)
        return;
    if (Thumbnails)
        Thumbnails->PublishImages(*Services.UiTextures);
    for (const ViewImage& image : ViewImages)
    {
        const auto slot = std::ranges::find_if(ViewSlots, [&](const ViewSlot& s) {
            return s.Viewport->Id == image.Viewport;
        });
        // A view the composition skipped is still in whatever layout it was
        // acquired in.
        if (slot != ViewSlots.end())
            PublishTargetImage(*Services.UiTextures, image.Image, slot->Target.Display);
        else
            Services.UiTextures->WithdrawHostImage(image.Image);
    }
}

void EditorRenderFeature::PruneViewportTargets(const FrameContext& frame)
{
    PostEffects.Prune(LiveViewports, frame.Retirement);
    // Thumbnail targets are live as long as their entries are.
    if (Thumbnails)
    {
        Thumbnails->TrimToBudget(64);
        Thumbnails->AppendLiveViewports(LiveViewports);
    }
    Targets.Prune(LiveViewports);
}

void EditorRenderFeature::RecordViewportView(const FrameContext& frame, const FrameView& view)
{
    ViewSlot& slot = *static_cast<ViewSlot*>(view.User);
    RenderViewportOffscreen(frame, *slot.Viewport, slot.Target, view.Camera);
}

void EditorRenderFeature::UpdateShadowResidency(const FrameContext& frame)
{
    RenderLightSet& lights = QueueBuilder->Lights();

    // A different focus scene means different entity keys; reset instead of
    // aging the old scene's slot holders out through steal hysteresis.
    const RegistryId sceneRegistry = World.FocusDocument().GetScene().GetRegistry().Id;
    if (!(sceneRegistry == ShadowSceneRegistry))
    {
        Residency.Reset();
        ShadowSceneRegistry = sceneRegistry;
    }

    // Depth bias bakes into tiles at record time, so cached tiles keep an old
    // bias until re-rendered; a bias cvar edit invalidates them all.
    if (lights.ShadowBiasConstant != ShadowBiasConstant
        || lights.ShadowBiasSlope != ShadowBiasSlope)
    {
        Residency.InvalidateAll();
        ShadowBiasConstant = lights.ShadowBiasConstant;
        ShadowBiasSlope = lights.ShadowBiasSlope;
    }

    const std::span<const SpotShadowRequest> requests =
        QueueBuilder->BuildShadowRequests(ShadowScoreOrigin());
    const std::span<const PointShadowRequest> pointRequests =
        QueueBuilder->BuildPointShadowRequests(ShadowScoreOrigin());

    // The diff always swaps its tables so a later OnChange acquisition sees
    // current history; events are only worth emitting while someone caches.
    CasterEvents.clear();
    CasterDiff.Apply(QueueBuilder->Casters().Records,
                     Residency.HasOnChangeSlots(), CasterEvents);

    const ShadowResidencyBudgets budgets =
        EngineConsoleBuiltins::ReadShadowResidencyBudgets(Console);
    Residency.Update(requests, pointRequests, CasterEvents, budgets);
    Residency.ApplyGrants(lights);

    ShadowPass.Draw(frame, ShadowDepthPass::DrawContext{
                               .Lights = lights,
                               .Views = Residency.ScheduledViews(),
                               .PointFaces = Residency.ScheduledPointFaces(),
                               .Casters = QueueBuilder->Casters(),
                               .Meshes = *MeshCache,
                               .Residency = &Residency });

    ShadowFrame.Active = Lighting->HasAtlas() || Lighting->HasCubePool();
    ShadowFrame.FocusRegistry = sceneRegistry;
    ShadowFrame.Stats = Residency.FrameStats();
    ShadowFrame.Budgets = budgets;
    for (std::uint32_t slot = 0; slot < kMaxSpotShadows; ++slot)
        ShadowFrame.Slots[slot] = Residency.SlotInfo(slot);
    for (std::uint32_t slot = 0; slot < kMaxPointShadows; ++slot)
        ShadowFrame.PointSlots[slot] = Residency.PointSlotInfo(slot);
    ShadowFrame.Rows.clear();
    ShadowFrame.Rows.reserve(requests.size() + pointRequests.size());
    for (const SpotShadowRequest& request : requests)
    {
        ShadowResidencyReadout::LightRow row;
        row.Entity = request.Key.Entity;
        row.Type = GpuLightType::Spot;
        row.Score = request.Score;
        row.TileSize = request.TileSize;
        row.Policy = request.Policy;
        for (std::uint32_t slot = 0; slot < kMaxSpotShadows; ++slot)
        {
            const SpotShadowSlotInfo& info = ShadowFrame.Slots[slot];
            if (info.Live && info.Owner == request.Key)
            {
                row.Held = true;
                row.Slot = slot;
                break;
            }
        }
        ShadowFrame.Rows.push_back(row);
    }
    for (const PointShadowRequest& request : pointRequests)
    {
        ShadowResidencyReadout::LightRow row;
        row.Entity = request.Key.Entity;
        row.Type = GpuLightType::Point;
        row.Score = request.Score;
        row.TileSize = kPointShadowFaceExtent;
        row.Policy = request.Policy;
        for (std::uint32_t slot = 0; slot < kMaxPointShadows; ++slot)
        {
            const PointShadowSlotInfo& info = ShadowFrame.PointSlots[slot];
            if (info.Live && info.Owner == request.Key)
            {
                row.Held = true;
                row.Slot = slot;
                break;
            }
        }
        ShadowFrame.Rows.push_back(row);
    }
}

void EditorRenderFeature::DrawReflections(const RenderFrame& frame)
{
    Reflections->Show(World.FocusDocument());
    if (std::ranges::none_of(ViewSlots, [](const ViewSlot& slot) { return ShowsGameLook(*slot.Viewport); }))
        return;
    const double now = EditorViewSeconds();
    Reflections->Draw(frame,
                      { .Document = World.FocusDocument(),
                        .Queues = *QueueBuilder,
                        .Shadows = Residency,
                        .AssetReloads = RuntimeAssetsRef->Assets.ReloadCount() },
                      { .Eye = ShadowScoreOrigin(),
                        .FacesPerFrame = EngineConsoleBuiltins::ReadReflectionFacesPerFrame(Console),
                        .Seconds = static_cast<float>(now - std::exchange(ReflectionsDrawnAt, now)) });
}

ScratchNeed EditorRenderFeature::ScratchOfTheViews(std::uint64_t uniformAlignment) const
{
    ScratchNeed all{};
    for (const ViewSlot& slot : ViewSlots)
        for (const SceneDraw& draw : SceneDrawsFor(*slot.Viewport, slot.Camera))
            all = CombinedNeed(all, ScratchNeedsOf(draw.Meshes.Queue, uniformAlignment).Whole());
    return all;
}

Vec<3> EditorRenderFeature::ShadowScoreOrigin() const
{
    const EditorViewport* reference = Layout.Active();
    if (reference == nullptr
        || reference->Orientation != ViewportOrientation::Perspective)
    {
        for (const auto& viewport : Layout.All())
        {
            if (viewport != nullptr
                && viewport->Orientation == ViewportOrientation::Perspective)
            {
                reference = &*viewport;
                break;
            }
        }
    }
    if (reference == nullptr)
        return Vec<3>(0.0f, 0.0f, 0.0f);
    return reference->Camera.Position;
}

void EditorRenderFeature::RenderViewportOffscreen(const FrameContext& frame, EditorViewport& viewport,
                                                  const ViewportTargetCache::RenderView& target,
                                                  const CameraRenderData& camera)
{
    // The scene renderers derive their Vulkan viewport/scissor -- and, until they
    // are handed the camera above, their own aspect ratio -- from the viewport's
    // screen rect. The offscreen target is origin-(0,0) and sized to the target,
    // so override the rect for this pass and restore it after. Picking reads the
    // screen rect on the input path, not here.
    const Vec2d savedMin = viewport.RegionMin;
    const Vec2d savedMax = viewport.RegionMax;
    viewport.RegionMin = Vec2d(0.0f, 0.0f);
    viewport.RegionMax = Vec2d(static_cast<float>(target.Display.Extent.width),
                                static_cast<float>(target.Display.Extent.height));

    const SceneDisplayTargets targets{ .Scene = target.Scene, .Display = target.Display };
    ScenePostState post;
    const std::optional<ViewportTargetCache::OutlineViews> mask = MaterialPath && !SelectionOutlines.DrawOrder.empty()
        ? Targets.AcquireOutlineMask(viewport.Id)
        : std::nullopt;
    const std::uint32_t styleImage =
        mask.has_value() ? SelectionStyleImage.Update(SelectionOutlines.Styles) : UINT32_MAX;
    const bool outlining = mask.has_value() && styleImage != UINT32_MAX;
    if (!outlining)
        Targets.NoteOutlineMaskQuiet(viewport.Id);
    // A debug channel is shown as it is drawn.
    const bool previewsPost = PreviewPost && ShowsGameLook(viewport)
#ifdef SENCHA_ENABLE_RENDER_PROFILING
                          && WorldView.DebugViewMode == RenderDebugView::None
#endif
        ;
    const PresentationSettings preview = previewsPost ? PreviewSettings : PresentationSettings{};
    const std::vector<SceneDraw> scene = SceneDrawsFor(viewport, camera);
    const bool depthSampled = target.Display.DepthBindlessIndex != UINT32_MAX
        && std::ranges::any_of(scene, [](const SceneDraw& draw) {
               return MeshForwardPass::BlendedReadsOfScene(draw.Meshes.Queue, draw.Meshes.Materials,
                                                           draw.Meshes.Lights)
                   .Depth;
           });
    const ViewDrawFn drawBlended = [&](const FrameContext& local) { DrawSceneBlended(local, viewport, camera, scene); };
    ViewDraws draws;
    draws.Post = &post;
    draws.Scene = [&](const FrameContext& local) {
        DrawSceneSolid(local, viewport, camera, scene);
        if (!depthSampled)
            drawBlended(local);
    };
    if (depthSampled)
        draws.OverSceneDepth = drawBlended;
    draws.PostEffects = [&](const FrameContext& between) {
        PostEffects.Record(between, viewport.Id, preview, ViewOutput);
        if (!outlining)
            return;
        SelectionOutlines.UpdateScreenBounds(camera.ViewProjection);
        RecordOutlineMask(between,
                          OutlineMaskAttachments{ .Mask = mask->Mask,
                                                  .SceneDepth = { .View = target.Display.DepthView,
                                                                  .Format = target.Display.DepthFormat } },
                          [&](const FrameContext& scope) {
                              Forward.DrawOutlineMask(scope, camera, *MeshCache, *MaterialStore,
                                                      SkinnedMeshCacheRef, SelectionOutlines);
                          });
        PublishOutlineComposite(between, post, SelectionTiles,
                                OutlineCompositeTargets{ .MaskBindless = mask->Mask.BindlessIndex,
                                                         .StyleBindless = styleImage,
                                                         .Tiles = mask->Tiles },
                                SelectionOutlines.CompositeInputs(), camera.Projection, target.Display.Extent);
    };
    draws.Display = [&](const FrameContext& local) { DrawViewportChrome(local, viewport, camera); };
    RecordSceneThenDisplay(frame, targets, kSceneClear.color, Output, ViewOutput, draws);

    if (BloomEnabled)
        RecordViewportBloom(frame, viewport, target, camera);

    viewport.RegionMin = savedMin;
    viewport.RegionMax = savedMax;
}

bool EditorRenderFeature::ShowsGameLook(const EditorViewport& viewport)
{
    return viewport.Orientation == ViewportOrientation::Perspective;
}

std::vector<EditorRenderFeature::SceneDraw> EditorRenderFeature::SceneDrawsFor(const EditorViewport& viewport,
                                                                               const CameraRenderData& camera) const
{
    std::vector<SceneDraw> draws;
    if (!MaterialPath)
        return draws;
    const auto add = [&](const RenderQueue& queue, const RenderLightSet& lights, const Vec4& tint,
                         const EditorScene* washed = nullptr) {
        draws.push_back({ .Meshes = { .Camera = camera,
                                      .Lights = lights,
                                      .Queue = queue,
                                      .Meshes = *MeshCache,
                                      .Materials = *MaterialStore,
                                      .SkinnedMeshes = SkinnedMeshCacheRef,
                                      .BaseColorScale = tint },
                          .Washed = washed });
    };
    constexpr Vec4 kUntinted{ 1.0f, 1.0f, 1.0f, 1.0f };
    const bool solid = viewport.Shading == ViewportShading::Solid;

    // Context zones (open, visible, not the focus) draw dimmed and reduced: no
    // selection highlight, no hover glow, and picking never sees them. Placed meshes
    // cannot take the brushes' grey wash, so their tint folds it in: exact on white,
    // close on bright textures.
    const Vec4& wash = EditorTheme::ContextZoneOverlay;
    const Vec4 meshDim(1.0f - wash.W + wash.X * wash.W, 1.0f - wash.W + wash.Y * wash.W,
                       1.0f - wash.W + wash.Z * wash.W, 1.0f);
    EditorDocument& focusDocument = World.FocusDocument();
    World.VisitOpenZones(
        [&](ZoneId zone, EditorDocument& document, const ZoneViewState& view)
        {
            const auto builder = ContextBuilders.find(zone.Value);
            if (&document == &focusDocument || !view.VisibleInEditor || !solid || builder == ContextBuilders.end())
                return;
            add(builder->second->BrushQueue(), ContextLights, kUntinted, &document.GetScene());
            add(builder->second->MeshQueue(), ContextLights, meshDim);
        });

    // The focus zone draws exactly as a single document does, its placed meshes in
    // every viewport so they read regardless of shading.
    const RenderLightSet& lights = ShowsGameLook(viewport) ? Reflections->Lights() : QueueBuilder->Lights();
    if (solid)
        add(QueueBuilder->BrushQueue(), lights, kUntinted);
    add(QueueBuilder->MeshQueue(), lights, kUntinted);

    // Stages are lit by the focus scene; their own lights and casters are never
    // gathered (docs/editor/placement.md).
    const auto addStage = [&](const DocumentStage* stage, const Vec4& tint) {
        if (stage == nullptr || stage->Queues() == nullptr)
            return;
        add(stage->Queues()->BrushQueue(), lights, tint);
        add(stage->Queues()->MeshQueue(), lights, tint);
    };
    if (const SceneSourceStage* ghost = Ghost ? Ghost->Shown() : nullptr; ghost != nullptr)
        addStage(&ghost->Staged(), EditorTheme::PlacementGhostTint);
    if (Drafts)
    {
        addStage(Drafts->Added(), EditorTheme::DraftAddedTint);
        addStage(Drafts->Removed(), EditorTheme::DraftRemovedTint);
    }
    return draws;
}

void EditorRenderFeature::DrawSceneBackground(const FrameContext& local, EditorViewport& viewport,
                                              const CameraRenderData& camera)
{
    // A perspective viewport shows the game's background; an ortho one keeps the
    // flat editor backdrop, since a sky in a 2D working view describes nothing.
    const RenderLightSet& viewLights = QueueBuilder->Lights();
    if (ShowsGameLook(viewport) && viewLights.SkyEnabled)
    {
        Sky.Draw(local, MakeInverseSkyViewProjection(camera.View, camera.Projection),
                 SkyGradientOf(viewLights));
        return;
    }
    Backdrop.DrawViewport(local, viewport, ViewOutput);
}

void EditorRenderFeature::DrawCheckerScene(const FrameContext& local, EditorViewport& viewport,
                                           const CameraRenderData& camera)
{
    EditorDocument& focusDocument = World.FocusDocument();
    if (viewport.Shading == ViewportShading::Solid)
    {
        World.VisitOpenZones(
            [&](ZoneId, EditorDocument& document, const ZoneViewState& view)
            {
                if (&document != &focusDocument && view.VisibleInEditor)
                    BrushSolid.DrawViewportTinted(local, viewport, camera, document.GetScene(),
                                                  EditorTheme::ContextZoneDim);
            });
        BrushSolid.DrawViewport(local, viewport, camera, focusDocument.GetScene());
    }
    Meshes.DrawViewport(local, viewport, camera, focusDocument.GetScene());
}

// What the output pass transforms: light the scene emits. Colours tuned as editor
// chrome draw in DrawViewportChrome instead, against this depth.
void EditorRenderFeature::DrawSceneSolid(const FrameContext& local, EditorViewport& viewport,
                                         const CameraRenderData& camera, std::span<const SceneDraw> draws)
{
    DrawSceneBackground(local, viewport, camera);
    if (!MaterialPath)
        DrawCheckerScene(local, viewport, camera);
    std::vector<MeshForwardPass::DrawContext> queues;
    queues.reserve(draws.size());
    for (const SceneDraw& draw : draws)
        queues.push_back(draw.Meshes);
    (void)Forward.DrawOpaqueThenDecals(local, queues);
}

void EditorRenderFeature::DrawSceneBlended(const FrameContext& local, EditorViewport& viewport,
                                           const CameraRenderData& camera, std::span<const SceneDraw> draws)
{
    for (const SceneDraw& draw : draws)
    {
        (void)Forward.DrawBlended(local, draw.Meshes);
        if (draw.Washed != nullptr)
            BrushFills.DrawZoneOverlay(local, viewport, camera, *draw.Washed, EditorTheme::ContextZoneOverlay);
    }
}

void EditorRenderFeature::DrawViewportChrome(const FrameContext& local, EditorViewport& viewport,
                                             const CameraRenderData& camera)
{
    EditorDocument& focusDocument = World.FocusDocument();
    const EditorScene& scene = focusDocument.GetScene();

    Grid.DrawViewport(local, viewport, camera, GridCfg, GridStyleCache);

    World.VisitOpenZones(
        [&](ZoneId zone, EditorDocument& document, const ZoneViewState& view)
        {
            if (&document == &focusDocument || !view.VisibleInEditor)
                return;
            const EditorScene& contextScene = document.GetScene();
            if (viewport.Shading != ViewportShading::Solid)
            {
                const Vec4 dimmedWire(EditorTheme::ContextZoneDim.X, 0.0f, 0.0f, 1.0f);
                const auto it = ContextBuilders.find(zone.Value);
                if (SceneWire && it != ContextBuilders.end())
                    SceneWire->DrawWireframe(local, viewport, camera, contextScene,
                                             it->second->BrushDraws(), dimmedWire);
                else
                    Wireframe.DrawWireframe(local, viewport, camera, contextScene, dimmedWire);
            }
            Visuals.DrawViewport(local, viewport, camera, contextScene, EditorTheme::ContextZoneDim);
        });

    if (viewport.Shading != ViewportShading::Solid)
    {
        if (IBrushBodyRenderer* body = BodyRenderers[static_cast<std::size_t>(viewport.Shading)])
            body->DrawViewport(local, viewport, camera, scene);
    }
    else if (SceneWire && QueueBuilder && QueueBuilder->CompiledViewShowing())
    {
        // Lit cooked cells look like the live brushes; their triangle edges
        // are what shows the cook's cuts and cleanup.
        SceneWire->DrawCompiledEdges(local, viewport, camera);
    }
    if (const SceneSourceStage* ghost = Ghost ? Ghost->Shown() : nullptr;
        MaterialPath && ghost != nullptr && ghost->Staged().Queues() != nullptr)
        Visuals.DrawViewport(local, viewport, camera, ghost->Staged().Scene(), EditorTheme::PlacementGhostTint);
    if (MaterialPath && Drafts)
    {
        if (const DocumentStage* added = Drafts->Added(); added != nullptr && added->Queues() != nullptr)
        {
            Visuals.DrawViewport(local, viewport, camera, added->Scene(), EditorTheme::DraftAddedTint);
            Volumes.DrawViewport(local, viewport, camera, added->Queues()->BrushDraws());
        }
        if (const DocumentStage* removed = Drafts->Removed(); removed != nullptr && removed->Queues() != nullptr)
            Visuals.DrawViewport(local, viewport, camera, removed->Scene(), EditorTheme::DraftRemovedTint);
    }
    Visuals.DrawViewport(local, viewport, camera, scene, Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    if (QueueBuilder)
        Volumes.DrawViewport(local, viewport, camera, QueueBuilder->BrushDraws(), &scene, WorldView.ShowCutters);
    LightingVolumes.DrawViewport(local, viewport, camera, scene);
    Highlight.DrawViewport(local, viewport, camera, scene, *Session());
    if (WorldView.ShowZoneBounds || WorldView.StreamingPreview)
        ZoneBounds.DrawViewport(local, viewport, camera, World, WorldView);
    if (WorldView.ShowZoneGraph)
        ZoneGraph.DrawViewport(local, viewport, camera, World);
    DrawAcoustics(local, viewport, camera);
    Affordances.DrawViewport(local, viewport, camera);
    Preview.DrawViewport(local, viewport, camera);
    Annotations.DrawViewport(local, viewport, camera);
}

void EditorRenderFeature::DrawAcoustics(const FrameContext& frame, const EditorViewport& viewport,
                                        const CameraRenderData& camera)
{
    if (AcousticLines != nullptr && !AcousticLines->empty())
        WideLines.Submit(frame, viewport.Region(), camera, *AcousticLines, /*onTop*/ true, "Acoustics");
}

void EditorRenderFeature::RecordViewportBloom(const FrameContext& frame, EditorViewport& viewport,
                                              const ViewportTargetCache::RenderView& target,
                                              const CameraRenderData& camera)
{
    if (!target.Bloom.has_value())
        return;
    const RenderTargetView& source = (*target.Bloom)[0];
    const RenderTargetView& glow = (*target.Bloom)[1];
    const RenderTargetView& display = target.Display;

    // Render the active wireframe ON TOP (no depth test) into the bloom source, so the
    // glow comes from the full line instead of the depth-tested scene copy (which clips
    // itself against its own near surface). The crisp visible wireframe still depth-tests
    // in the scene pass; this is purely the glow's source. The viewport depth is attached
    // but untested (the wide-line pipeline expects a depth format). Then bloom it onto the
    // scene; the color ends in SHADER_READ_ONLY for the UI composite.
    {
        RenderTargetSession glowTarget(frame.Cmd, source);

        const Vec2d savedMin = viewport.RegionMin;
        const Vec2d savedMax = viewport.RegionMax;
        viewport.RegionMin = Vec2d(0.0f, 0.0f);
        viewport.RegionMax = Vec2d(static_cast<float>(source.Extent.width),
                                    static_cast<float>(source.Extent.height));

        OrderViewDepthAccess(frame.Cmd, display.DepthImage, display.DepthFormat);
        // Depth is attached but neither loaded nor stored: the wide-line pipeline
        // expects a depth format, and this pass does not test against it.
        RenderScopeDesc glowScope{};
        glowScope.Area.extent = source.Extent;
        glowScope.Color.View = source.ColorView;
        glowScope.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        glowScope.Color.Clear.color = { { 0.0f, 0.0f, 0.0f, 1.0f } };
        glowScope.ColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
        glowScope.Depth.View = display.DepthView;
        glowScope.Depth.LoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        glowScope.Depth.StoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        glowScope.Depth.Clear.depthStencil = kClearToFarPlane;
        glowScope.DepthFormat = display.DepthFormat;
        glowScope.Phase = RenderPhase::Offscreen;

        {
            const RenderScope glowRendering(frame, glowScope);
            Highlight.SubmitActiveGlowSource(glowRendering.Context(), viewport, camera,
                                             World.FocusDocument().GetScene());
        }

        viewport.RegionMin = savedMin;
        viewport.RegionMax = savedMax;
    }

    // Outside the session: the bloom chain samples the source, which the session's
    // exit is what makes readable.
    Bloom.Blur(frame, source.BindlessIndex, source.Extent, glow, source, BloomParamsCache);

    RenderTargetSession composite(frame.Cmd, display, RenderTargetPlanes::ColourOnly);
    RenderScopeDesc desc{};
    desc.Area.extent = display.Extent;
    desc.Color.View = display.ColorView;
    desc.ColorFormat = kSceneColorFormat;
    const RenderScope scope(frame, desc);
    Bloom.Composite(scope.Context(), glow.BindlessIndex, UINT32_MAX, BloomParamsCache.Intensity);
}

void EditorRenderFeature::Teardown()
{
    // The UI stops naming the view images before the targets behind them go.
    ViewSlots.clear();
    PublishViewImages();
    Thumbnails.reset();
    Studio.reset();
    if (Reflections)
        Reflections->Teardown();
    Reflections.reset();
    PostEffects.Teardown();
    // Scene resources first: the brush GPU meshes and material refs below are
    // borrowed from the editor's asset caches, which outlive this feature only
    // because the host removes it before releasing them.
    BodyRenderers[static_cast<std::size_t>(ViewportShading::Wireframe)] = &Wireframe;
    MaterialPath = false;
    Highlight.SetInstancing(nullptr, nullptr, nullptr);
    SceneWire.reset();
    ContextBuilders.clear();
    QueueBuilder.reset();
    BrushBakes.Clear();
    MeshCache = nullptr;
    SkinnedMeshCacheRef = nullptr;
    MaterialStore = nullptr;

    Backdrop.Teardown();
    Sky.Teardown();
    Output.Teardown();
    SelectionStyleImage.Teardown();
    SelectionTiles.Teardown();
    Grid.Teardown();
    Solid.Teardown();
    Forward.Teardown();
    ShadowPass.Teardown();
    Lighting->Teardown();
    Lines.Teardown();
    InstancedLines.Teardown();
    InstancedFill.Teardown();
    WideLines.Teardown();
    Fills.Teardown();
    Targets.Teardown();
    Bloom.Teardown();
}
