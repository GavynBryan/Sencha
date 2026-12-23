#pragma once

#include <assets/cook/CookDiagnostic.h>
#include <assets/cook/LightingCookParams.h>
#include <assets/cook/CookControl.h>
#include <assets/cook/LinkedLightTransport.h>
#include <navigation/NavigationFile.h>
#include <assets/cook/ProbeBake.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <project/CookProfile.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Editor-side level cook. Collection snapshots editor and asset state on the
// owner thread. Execution consumes only that immutable snapshot and publishes
// staged artifacts, so the same kernel supports synchronous tools and the
// editor's background CookSession.

struct AcousticCookSummary
{
    std::uint32_t NodeCount = 0;
    std::uint32_t OpeningCount = 0;
    std::uint32_t CellCount = 0;
    float SmallestCell = 0.0f;
    std::uint32_t GapsLeftOut = 0;
    std::uint32_t PartingsLeftOut = 0;

    bool operator==(const AcousticCookSummary&) const = default;
};

struct DocumentCookResult
{
    bool                     Success = false;
    bool                     CacheHit = false;
    bool                     Cancelled = false;
    std::string              ProfileId;
    std::string              Error;
    std::vector<std::string> ReusedSteps;
    std::vector<std::string> GeneratedMeshPaths; // asset:// per cell, fluid surface and mesh of decals, in cook order
    std::filesystem::path    CookedScenePath;
    std::vector<std::string> WithdrawnPaths; // asset://, published before and gone since this cook
    uint64_t                 ContentHash = 0; // the hash the cooked cache keyed this cook by
    std::size_t              CellCount = 0;
    std::size_t              DirectLightCount = 0;   // lights baked this cook
    std::size_t              ProbeVolumeCount = 0;   // authored volumes baked
    std::size_t              ProbeCount = 0;         // total probes across them
    std::uint32_t            LightmapAtlasWidth = 0; // 0 when nothing baked
    std::uint32_t            LightmapAtlasHeight = 0;
    // The luxel size the atlas actually packed at; differs from the requested
    // size only when MaxAtlasSize forced a density clamp (worth a log line).
    float                    EffectiveLuxelSize = 0.0f;
    // Linked halos the bake followed, and the transport work this cook did
    // through them. A reused step did none.
    std::size_t              LinkedHaloCount = 0;
    LinkedTransportCounters  LinkedDirect;
    LinkedTransportCounters  LinkedProbes;
    std::size_t              NavigationTileCount = 0;    // across every profile
    std::size_t              NavigationPolygonCount = 0;
    std::optional<AcousticCookSummary> Acoustics; // of the bake, or of the one reused
    std::vector<std::uint32_t> DecalsOnNothing;    // by place in DecalCookInput::Decals
    std::vector<std::int32_t>  CrowdedDecalOrders; // of decals in more runs of a material than one mesh draws
    // Structured problems from cook steps, naming the authored record at fault.
    // Any Error also fails the cook and sets Error.
    std::vector<CookDiagnostic> Diagnostics;
};

struct DocumentCookOptions
{
    // Null selects the protected Full profile.
    const CookProfile* Profile = nullptr;
    bool ForceRebuild = false;
    std::shared_ptr<CookControl> Control{};
    // Optional prefix for content-addressed publication. World cooks use this
    // so the manifest switches generations only after every zone succeeds.
    std::string OutputNamespace{};
};

[[nodiscard]] const CookProfile& SelectedCookProfile(const DocumentCookOptions& options);

// What the rest of a world offers one zone's cook: the other zones' bake halos,
// the light its links carry in, and the navigation links its same-zone world
// links give it (WorldLinkNavLinks).
struct WorldCookZoneInput
{
    std::span<const ProbeHaloZone> Zones;
    std::span<const LinkedBakeHalo> Links;
    std::span<const NavLinkRecord> NavLinks;
};

class CookSourceFiles;
class EditorDocument;
class LoggingProvider;
struct RuntimeAssets;
struct DocumentCookRequest;
struct DocumentCookSnapshot;

// Immutable, move-only snapshot consumed by the long-running cook backend.
// Collection resolves editor registry state and asset handles on the caller's
// thread; execution never touches the live document or AssetSystem.
class DocumentCookInput
{
public:
    struct Data;

    DocumentCookInput(DocumentCookInput&&) noexcept;
    DocumentCookInput& operator=(DocumentCookInput&&) noexcept;
    ~DocumentCookInput();

    DocumentCookInput(const DocumentCookInput&) = delete;
    DocumentCookInput& operator=(const DocumentCookInput&) = delete;

    // The resolved policy and captured document state. Exposed so collection is
    // testable without executing a cook.
    [[nodiscard]] const DocumentCookRequest& Request() const;
    [[nodiscard]] const DocumentCookSnapshot& Snapshot() const;

private:
    explicit DocumentCookInput(std::unique_ptr<Data> data);
    std::unique_ptr<Data> Input;

    friend std::optional<DocumentCookInput> CollectDocumentCookInput(
        const EditorDocument&, CookSourceFiles&, double,
        LoggingProvider&, RuntimeAssets*, const LightingCookParams&,
        const WorldCookZoneInput&, const DocumentCookOptions&, std::string*);
    friend DocumentCookResult ExecuteDocumentCook(
        DocumentCookInput, std::string_view, std::string_view,
        const std::filesystem::path&, LoggingProvider&);
};

[[nodiscard]] std::optional<DocumentCookInput> CollectDocumentCookInput(
    const EditorDocument& document,
    CookSourceFiles& files,
    double cellSize,
    LoggingProvider& logging,
    RuntimeAssets* assets = nullptr,
    const LightingCookParams& lightmapParams = {},
    const WorldCookZoneInput& fromWorld = {},
    const DocumentCookOptions& options = {},
    std::string* error = nullptr);

[[nodiscard]] DocumentCookResult ExecuteDocumentCook(
    DocumentCookInput input,
    std::string_view levelName,
    std::string_view sourceRel,
    const std::filesystem::path& assetsRoot,
    LoggingProvider& logging);

// Cooks the authored level at `authoredLevelPath` into `assetsRoot`. cellSize is
// the spatial grid size (a cvar at the call site). Requires
// RegisterDocumentSerializers() to have run (the cooked-scene assembly uses the
// scene serializers for passthrough game components). Brush-only: passthrough
// entities carrying asset-handle components (e.g. StaticMesh props) need the
// live overload, which supplies the asset system to resolve their refs.
// `logging` and `assets` are optional: null logging cooks silently (headless),
// null assets cooks brush-only (passthrough asset-handle components need the
// shared asset system to resolve their refs). The level cooks without a world
// (CollectLevelCookInput); a world's zones cook through CookWorld.
[[nodiscard]] DocumentCookResult CookDocument(const std::filesystem::path& authoredLevelPath,
                                        const std::filesystem::path& assetsRoot,
                                        double cellSize,
                                        LoggingProvider* logging = nullptr,
                                        RuntimeAssets* assets = nullptr,
                                        const LightingCookParams& lightmapParams = {},
                                        const DocumentCookOptions& options = {});

// A level's bake-occluding geometry (brush faces and placements that cast into
// the bake): triangles, their bounds and a content hash over them, as a
// neighbour zone's cook and light through a link read it.
[[nodiscard]] ProbeHaloZone CollectBakeHalo(const EditorDocument& document, CookSourceFiles& files,
                                            const RuntimeAssets* assets = nullptr);

// The lights a document's bake reads, in world space: its Direct lights, and
// with includeIndirect its Indirect lights too, whose bounce feeds probes.
[[nodiscard]] std::vector<BakeDirectLight> CollectBakeLights(const EditorDocument& document, bool includeIndirect);

// Cooks the live (possibly unsaved) editor document, named `levelName` (the
// artifact stem). The document is snapshotted internally, so the caller's
// document is not modified. This is the editor Cook button's path: author, cook,
// play without a save-to-disk round trip. `assets` is the shared engine asset
// system (the same one the editor authored through and the runtime loads with),
// so passthrough asset-handle components serialize handle->path consistently;
// null cooks brush-only (no prop support), the headless path tests use without
// graphics. `logging` is required (a sink-less provider is fine for headless).
[[nodiscard]] DocumentCookResult CookDocument(const EditorDocument& liveDocument,
                                        std::string_view levelName,
                                        const std::filesystem::path& assetsRoot,
                                        double cellSize,
                                        LoggingProvider& logging,
                                        RuntimeAssets* assets = nullptr,
                                        const LightingCookParams& lightmapParams = {},
                                        const DocumentCookOptions& options = {});

// What a cook of `document` sets at the top of its scene.
struct CookedTop
{
    std::vector<EntityId> Entities; // each one it passes through without its parent
    std::vector<EntityId> Cells;    // each brush whose faces it cooks into cells, apart from every entity

    [[nodiscard]] std::size_t Count() const { return Entities.size() + Cells.size(); }
};
[[nodiscard]] CookedTop CookedTopEntities(const EditorDocument& document);

// Loads a saved scene the way every cook reads one. contentRoots are all of the project's, its
// assets root among them: the scene is named by its place in them and what it places is found there.
// Asset-handle components resolve through `assets` when given.
[[nodiscard]] bool LoadDocumentForCook(EditorDocument& document,
                                       const std::filesystem::path& authoredScenePath,
                                       std::span<const std::filesystem::path> contentRoots,
                                       RuntimeAssets* assets,
                                       std::string* error = nullptr);
