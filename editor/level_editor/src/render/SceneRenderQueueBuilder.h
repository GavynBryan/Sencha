#pragma once

#include "BrushBakeCache.h"
#include "BrushDrawSet.h"
#include "FluidSurfaceDraws.h"
#include "LiveDecals.h"
#include "PendingDecal.h"
#include "StillSurfaces.h"

#include <ecs/EntityId.h>
#include <math/Mat.h>
#include <render/MaterialCache.h>   // MaterialHandle
#include <render/LightSelection.h>
#include <render/MeshDrawInstance.h>
#include <render/RenderLight.h>
#include <render/RenderQueue.h>
#include <render/ShadowCasterSet.h>
#include <render/ShadowResidencyTypes.h>
#include <render/static_mesh/StaticMeshHandle.h>

class SkinnedMeshCache;

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class EditorDocument;
class AssetSystem;
class StaticMeshCache;
class MaterialSetCache;
class TextureCache;
class LoggingProvider;
class World;
struct PendingPlacement;
struct SkinnedMeshComponent;
struct StaticMeshComponent;
class Logger;
struct Registry;

//=============================================================================
// SceneRenderQueueBuilder
//
// Produces the editor's per-frame draw queues from the document so the Solid
// viewport renders the exact GpuStaticMesh + bindless Material the runtime
// ships (WYSIWYG). Each distinct brush mesh is tessellated and baked through
// the SAME brush cook kernel the offline cook and PIE use (CollectBrushGeometry
// + BakeBrushFacesToStaticMesh) into the shared BrushBakeCache, and every
// evaluated piece is emitted as an instance of its baked mesh at the piece's
// world placement, so an Array of a hundred copies is one upload and one
// instanced run per material. Placed meshes are already GPU-resident (loaded
// through the AssetSystem), so their handles are emitted directly.
//
// Two queues because the per-viewport draw policy differs: brushes follow the
// viewport's shading mode (only Solid viewports draw them through here),
// placed meshes draw in every viewport. Both are camera-independent and built
// once per frame; the per-viewport camera is applied at draw time.
//
// The light set carries the scene's packed lights; shadowed point and spot
// lights are gathered as candidates and emitted as residency requests on
// demand, so the editor runs the same arbiter the game does.
// The caster set gathers the brush and placed-mesh sections that cast
// (engine caster policy) plus the per-entity diff records driving OnChange
// invalidation, so the shadow depth pass renders the same atlas the game
// would for this scene.
//
// CPU/asset only (no Vulkan) so it can be unit-tested headlessly.
//=============================================================================
struct OutlineFrame;

class SceneRenderQueueBuilder
{
public:
    // `skinnedMeshes` is optional the same way `textures` is: without it,
    // skinned placements simply emit nothing.
    SceneRenderQueueBuilder(AssetSystem& assets,
                            BrushBakeCache& bakes,
                            StaticMeshCache& meshes,
                            MaterialCache& materials,
                            MaterialSetCache& materialSets,
                            LoggingProvider& logging,
                            TextureCache* textures = nullptr,
                            SkinnedMeshCache* skinnedMeshes = nullptr);
    ~SceneRenderQueueBuilder();

    SceneRenderQueueBuilder(const SceneRenderQueueBuilder&) = delete;
    SceneRenderQueueBuilder& operator=(const SceneRenderQueueBuilder&) = delete;

    // Rebuild both queues from the given document (per-call so the workspace can
    // swap the edited document without touching this builder). Brush meshes are
    // baked only when a distinct mesh's content is new to the cache (an idle
    // frame, a Count drag, or a transform edit uploads nothing); placements and
    // placed-mesh items are re-emitted each call.
    // `outlines`, when given, also receives the sections of the entities it names. A decal `pending` shows among the
    // placed ones.
    void Build(const EditorDocument& document, OutlineFrame* outlines = nullptr,
               const PendingPlacement* pending = nullptr);

    // Scores the gathered shadow candidates against the given origin (the
    // focus viewport's camera) and emits residency requests, score descending
    // with stable key ties: the order the arbiter treats as priority. Unlike
    // the game's extraction there is no frustum cull; every viewport samples
    // the one atlas, so the camera only ranks, never excludes.
    [[nodiscard]] std::span<const SpotShadowRequest> BuildShadowRequests(
        const Vec<3>& viewOrigin);
    [[nodiscard]] std::span<const PointShadowRequest> BuildPointShadowRequests(
        const Vec<3>& viewOrigin);

    // The compiled view: while enabled and loaded, the solid queues show the
    // LAST COOK's scene (its cells, as cleanup left them, and its placements)
    // instead of the live brush solids, with the baked lightmaps or without
    // them (PreviewLightmaps). The wireframe draws the cooked triangles
    // (CompiledEdges) rather than the brushes' edges. It is a snapshot: it
    // goes stale when the document diverges from the cook that produced it
    // (the badge; another cook refreshes it). Selection and gizmo overlays are
    // untouched.
    struct LightmapPreviewSource
    {
        std::filesystem::path CookedScenePath;
        // False for a cook found on disk from an earlier session: nothing says
        // it matches the document, so it reads stale until a cook here.
        bool CookedThisSession = true;
    };
    void SetLightmapPreview(const LightmapPreviewSource& source);
    // Drops the snapshot, for a focus with no cook to show.
    void ClearLightmapPreview();
    void SetLightmapPreviewEnabled(bool enabled)
    {
        // The preview overwrites the brush queue while on; coming back needs
        // the retained brush draws emitted again.
        if (PreviewEnabled && !enabled)
            EmittedVersion.reset();
        PreviewEnabled = enabled;
    }
    [[nodiscard]] bool LightmapPreviewEnabled() const { return PreviewEnabled; }
    [[nodiscard]] bool LightmapPreviewLoaded() const { return PreviewRegistry != nullptr; }
    [[nodiscard]] bool LightmapPreviewStale() const { return PreviewStale; }
    // Whether the compiled view draws the baked lightmaps; without them the
    // cooked geometry is lit as the live view is.
    void SetPreviewLightmaps(bool on)
    {
        PreviewLightmaps = on;
    }
    [[nodiscard]] bool PreviewLightmapsShown() const { return PreviewLightmaps; }
    [[nodiscard]] bool CompiledViewShowing() const { return PreviewEnabled && PreviewRegistry != nullptr; }

    // One cooked mesh's triangle edges as line pairs in its own frame, and the
    // world placements (rows, as the instanced line shader reads them) it is
    // drawn at.
    struct CompiledEdges
    {
        std::vector<Vec3d> Lines;
        std::vector<Mat4>  Rows;
    };
    [[nodiscard]] std::span<const CompiledEdges> CompiledWireframe() const { return PreviewEdges; }

    [[nodiscard]] const RenderQueue& BrushQueue() const { return Brushes; }
    [[nodiscard]] const BrushDrawSet& BrushDraws() const { return Draws; }
    [[nodiscard]] const LiveDecals& ShownDecals() const { return Decals; }
    [[nodiscard]] const RenderQueue& MeshQueue() const { return PlacedMeshes; }

    // The surfaces of the last Build that the game would draw and that do not move. Pictures of rooms are drawn from
    // these. Gathered when asked for, the brushes only when they changed.
    struct StillView
    {
        const StillSurfaces& Brushes;
        const StillSurfaces& Placed;
    };
    [[nodiscard]] StillView StillOnes();
    // Every usable light of the document that is visible, in no order.
    [[nodiscard]] std::span<const ForwardLightCandidate> ShownLights() const { return LightCandidates; }
    [[nodiscard]] const RenderLightSet& Lights() const { return SceneLights; }
    [[nodiscard]] RenderLightSet& Lights() { return SceneLights; }
    [[nodiscard]] const ShadowCasterSet& Casters() const { return SceneCasters; }
    [[nodiscard]] ShadowCasterSet& Casters() { return SceneCasters; }

private:
    void EmitBrushQueue();
    void GatherStillBrushes();
    void GatherStillMeshes();
    // Calls `onPiece(drawMesh, mesh, placement)` for each solid piece whose mesh is there.
    template <typename OnPiece>
    void VisitSolidPieces(const BrushDrawEntity& entity, OnPiece&& onPiece) const;
    // Calls `onDraw(visibleInGame, instance, mesh, slotMaterials)` for each solid piece of a brush and each fluid's surface.
    template <typename OnDraw>
    void VisitBrushDraws(OnDraw&& onDraw) const;
    void RebuildBrushCasters(const EditorDocument& document);
    void EmitPreviewQueue();

    // What a mesh component draws where it stands; a skinned one at rest.
    struct ResolvedMesh
    {
        MeshDrawInstance Instance;
        const GpuStaticMesh* Mesh = nullptr;
        std::span<const MaterialHandle> SlotMaterials;
    };
    // Nothing for a component that is hidden or whose mesh or materials are not loaded.
    [[nodiscard]] std::optional<ResolvedMesh> Resolve(const StaticMeshComponent& renderer,
                                                      const Transform3f& toWorld) const;
    [[nodiscard]] std::optional<ResolvedMesh> Resolve(const SkinnedMeshComponent& renderer,
                                                      const Transform3f& toWorld) const;
    [[nodiscard]] std::optional<ResolvedMesh> Place(MeshDrawInstance instance, const GpuStaticMesh* mesh,
                                                    MaterialSetHandle materials, const Transform3f& toWorld) const;

    [[nodiscard]] static ShownMesh ShownAs(const World& world, EntityId entity, const StaticMeshComponent& renderer,
                                           const Transform3f& toWorld, const ResolvedMesh& drawn);

    // Fills PlacedMeshes, unsorted, and ShownMeshes.
    void BuildMeshQueue(const EditorDocument& document, OutlineFrame* outlines);
    void BuildLights(const EditorDocument& document);
    void BuildShadowCasters(const EditorDocument& document);

    AssetSystem& Assets;
    BrushBakeCache& Bakes;
    StaticMeshCache& Meshes;
    MaterialCache& Materials;
    MaterialSetCache& MaterialSets;
    TextureCache* Textures = nullptr;
    SkinnedMeshCache* SkinnedMeshes = nullptr;
    LoggingProvider& Logging;
    Logger& Log;

    // The retained brush representation; the brush queue and the brush caster
    // set below are emitted from it only when its version moves.
    BrushDrawSet Draws;
    // Drawn with the brushes: a viewport that shows them solid shows these.
    FluidSurfaceDraws FluidSurfaces;
    LiveDecals Decals;
    PendingDecal NextDecal;
    std::vector<ShownMesh> ShownMeshes; // this frame's static ones, or the compiled view's cooked ones
    std::optional<std::uint64_t> EmittedVersion; // of Draws; none when the brush queue holds something else
    StillSurfaces StillBrushes;
    StillSurfaces StillMeshes;
    bool StillBrushesAreCurrent = false; // with the brush queue
    ShadowCasterSet BrushCasters;                 // retained; bulk-copied into SceneCasters each frame

    // The cooked-scene snapshot backing the baked-lighting preview, loaded
    // through the editor's asset caches. DocHash captures the document state
    // (brush, light, and probe-volume content) the snapshot corresponds to;
    // divergence flags the stale badge but keeps rendering the snapshot (no
    // flicker).
    std::unique_ptr<Registry> PreviewRegistry;
    std::uint64_t PreviewDocHash = 0;
    std::uint64_t CurrentDocHash = 0;
    std::uint64_t LightsHash = 0;                 // folded during BuildLights
    bool PreviewEnabled = false;
    bool PreviewStale = false;
    bool PreviewUnverified = false; // the snapshot came from an earlier session
    bool PreviewLightmaps = true;
    std::vector<CompiledEdges> PreviewEdges;     // loaded with the snapshot

    RenderQueue Brushes;
    RenderQueue PlacedMeshes;
    RenderLightSet SceneLights;
    ShadowCasterSet SceneCasters;
    std::vector<ForwardLightCandidate> LightCandidates;
    bool LightSelectionCurrent = false;
    std::vector<SpotShadowRequest> ShadowRequests;
    std::vector<PointShadowRequest> PointShadowRequests;
};
