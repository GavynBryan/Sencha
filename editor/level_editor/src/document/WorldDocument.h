#pragma once

#include "EditorDocument.h"

#include "viewport/WorldViewSettings.h"

#include <navigation/NavigationFile.h>
#include <zone/ContentRiskRecord.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldTopologyCook.h>
#include <zone/WorldPartitionIndex.h>
#include <zone/WorldPartitionManifest.h>

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

// Per-zone editor view state. Editability is NOT here: the focus zone is the one
// editable zone, derived, never stored.
struct ZoneViewState
{
    bool VisibleInEditor = true;
};

struct MigratedTransitionLink
{
    TransitionId Forward;
    TransitionId Reverse;
    LinkId Link;
};

struct LegacyTransitionMigrationReport
{
    std::vector<MigratedTransitionLink> Links;
    std::vector<TransitionId> Unresolved;
    std::size_t CollapsedPairs = 0;
};

// A link in the link host document that names an aperture.
struct ApertureClaim
{
    PersistentEntityId Link;
    WorldLink Value;
    bool IsEndB = false;

    [[nodiscard]] ZoneId PartnerZone() const { return IsEndB ? Value.ZoneA : Value.ZoneB; }
    [[nodiscard]] PersistentEntityId Partner() const
    {
        return IsEndB ? Value.EndpointA.Target : Value.EndpointB.Target;
    }
};

// The authored partition manifest and the open zone documents: a world (.sworld),
// or a level without one held as its one zone, kSceneLevelZone. Constructed
// holding an empty level. docs/zone/links.md, "A level without a world".
class WorldDocument
{
public:
    // Where every document this world owns resolves asset:// scene sources.
    // The level workspace supplies the project's roots; cook drivers supply their
    // assets root. Applied to the documents that already exist and to every
    // one created afterwards.
    void SetContentRoots(std::vector<std::filesystem::path> roots);
    [[nodiscard]] const std::vector<std::filesystem::path>& ContentRoots() const { return ContentRoots_; }

    // Whether a person's view of a world -- its focus, open zones and
    // overlays -- is read from and written to the world's .user.json sidecar.
    // A tool that opens a world to answer questions ignores it, so its answers
    // do not depend on, or disturb, anyone's view.
    enum class UserState : std::uint8_t
    {
        Sidecar,
        Ignored,
    };

    explicit WorldDocument(LoggingProvider& logging, UserState userState = UserState::Sidecar);
    ~WorldDocument();   // writes the user sidecar so view state survives exit

    // Forwarded to every zone document, present and future.
    void SetAssetEnvironment(RuntimeAssets& assets);

    // The provider zone documents log through; command factories that refuse an
    // operation report through it too.
    [[nodiscard]] LoggingProvider& Logging() { return Logging_; }

    // Non-owning; the workspace's world view state rides the user sidecar with
    // the zone view states, so it persists per user alongside them.
    void BindViewSettings(WorldViewSettings* settings) { ViewSettings_ = settings; }
    [[nodiscard]] WorldViewSettings* ViewSettings() { return ViewSettings_; }

    // Mode and files.
    [[nodiscard]] bool IsWorld() const { return WorldMode_; }
    [[nodiscard]] std::string_view WorldPath() const { return WorldPath_; }

    // Absolute path for a zone's project-relative scene ref (resolved against
    // the world file's directory). The world cook reads authored scenes through
    // this so it opens exactly the files the editor saves.
    [[nodiscard]] std::string ResolveScenePath(std::string_view sceneRef) const;
    // True when the file parses as a world manifest (format_version plus a
    // zones array). Open routing sniffs content, not just the extension: a
    // world saved under the wrong extension must still open as a world.
    [[nodiscard]] static bool IsWorldManifestFile(std::string_view path);
    bool LoadWorld(std::string_view path);          // parses .sworld; sidecar or start zone picks focus
    bool SaveWorld();
    // After a save lands source files on disk: every open document that
    // depends on one of them re-projects from the fresh content.
    void PropagateSavedSources(std::span<const std::string> savedSources);                                // world file + every dirty zone document + sidecar
    // Enforces the .sworld extension (replacing whatever the dialog produced)
    // so saved worlds always round-trip through the extension fast path.
    bool SaveWorldAs(std::string_view path);
    void NewWorld(std::string_view name);            // one minted graph and zone, focus on it

    // True when Save can write without asking for a path: the world file in
    // world mode, the level's file otherwise.
    [[nodiscard]] bool HasSaveTarget() const;

    // A level's file actions. Called in world mode they close the world
    // (persisting its sidecar) first.
    void New();
    bool Load(std::string_view path);
    bool Save();
    bool SaveAs(std::string_view path);

    // Manifest validation plus the editor-side scene-resolvability check, rerun
    // on world load, save, and every manifest verb. Errors are logged as they
    // are produced; the records stay here for the partition panel to display.
    // The link host's docks and links as the topology cook reads them. False
    // with `error` set when a dock has no transform.
    [[nodiscard]] bool CollectAuthoredTopology(std::vector<AuthoredDockCookInput>& docks,
                                               std::vector<AuthoredLinkCookInput>& links,
                                               std::string* error = nullptr) const;
    [[nodiscard]] static bool CollectAuthoredTopology(const EditorDocument& linkHost,
                                                      std::vector<AuthoredDockCookInput>& docks,
                                                      std::vector<AuthoredLinkCookInput>& links,
                                                      std::string* error = nullptr);
    // The link apertures one zone's document holds, as the topology cook reads them.
    static void CollectAuthoredApertures(const EditorDocument& zoneDocument, ZoneId zone,
                                         std::vector<AuthoredApertureCookInput>& apertures);
    // An error for each link `zoneDocument` holds when that zone is not where
    // its world keeps links: a link in a world belongs in the world scene.
    static void ReportLinksOutsideHost(const EditorDocument& zoneDocument, ZoneId zone,
                                       const WorldPartitionManifest& manifest,
                                       std::vector<ContentRiskRecord>& records);
    // WorldLinkNavLinks for `zone`, its apertures read from `zoneDocument` (the zone
    // or a draft of it).
    [[nodiscard]] std::vector<NavLinkRecord> WorldLinkNavLinksOf(const EditorDocument& zoneDocument,
                                                                 ZoneId zone) const;

    [[nodiscard]] std::span<const ContentRiskRecord> ValidationRecords() const
    {
        return ValidationRecords_;
    }
    // The links naming `aperture`, in the link host's order, as the last
    // validation found them.
    [[nodiscard]] std::span<const ApertureClaim> ApertureClaims(PersistentEntityId aperture) const;
    // The entity holding the link `link`, as the last validation found it;
    // invalid when none does.
    [[nodiscard]] PersistentEntityId LinkEntity(LinkId link) const;

    // A level without a world answers its one-zone manifest.
    [[nodiscard]] WorldPartitionManifest& Manifest() { return Manifest_; }
    [[nodiscard]] const WorldPartitionManifest& Manifest() const { return Manifest_; }
    [[nodiscard]] const WorldPartitionIndex& Index() const;    // rebuilt on manifest edits

    // Zone lifecycle. LoadZone deserializes the zone's scene into a fresh
    // EditorDocument (Context state). UnloadZone refuses (returns false, logs)
    // when that zone document is dirty or is the focus zone; saving or focusing
    // elsewhere first is the caller's job.
    bool LoadZone(ZoneId zone);
    bool UnloadZone(ZoneId zone);
    [[nodiscard]] bool IsZoneOpen(ZoneId zone) const;
    bool SetZoneVisible(ZoneId zone, bool visible);

    // An open zone's document, for cross-zone operations (the move command).
    // Null when the zone is not open.
    [[nodiscard]] EditorDocument* ZoneDocument(ZoneId zone);

    // The world scene: authored global content, one document per world, open
    // whenever the world is open. It is not a zone: no ZoneId, no view state,
    // no bounds, never in OpenZones_ or the manifest zone list. World mode
    // only (asserts).
    [[nodiscard]] EditorDocument& WorldSceneDocument();
    [[nodiscard]] const EditorDocument& WorldSceneDocument() const;

    // Where links live: the world scene, or a level's own document.
    [[nodiscard]] EditorDocument& LinkHostDocument();
    [[nodiscard]] const EditorDocument& LinkHostDocument() const;

    // Focus. SetFocusZone loads the zone if needed, then fires
    // OnEditedDocumentChanged (after the switch; the workspace uses it to reset
    // interaction state).
    // FocusWorldScene focuses the world scene instead of any zone: while it is
    // focused FocusZone() is invalid and every zone is context.
    bool SetFocusZone(ZoneId zone);
    bool FocusWorldScene();
    [[nodiscard]] bool IsWorldSceneFocused() const { return WorldSceneFocused_; }
    [[nodiscard]] ZoneId FocusZone() const { return FocusZone_; }
    // Zone selection is shared presentation state, distinct from the active
    // editing document. Single-clicking a graph/world row selects; explicit
    // focus (normally double-click) loads and activates it.
    bool SelectZone(ZoneId zone);
    [[nodiscard]] ZoneId SelectedZone() const { return SelectedZone_; }
    [[nodiscard]] EditorDocument& FocusDocument();
    [[nodiscard]] const EditorDocument& FocusDocument() const;

    // Deterministic iteration for rendering and the tree: manifest order.
    // fn(ZoneId, EditorDocument&, const ZoneViewState&), open zones only.
    template <typename Fn>
    void VisitOpenZones(Fn&& fn)
    {
        for (const ZoneHeader& zone : Manifest_.Zones)
        {
            const auto it = OpenZones_.find(zone.Id);
            if (it == OpenZones_.end())
                continue;
            fn(zone.Id, *it->second.Document, it->second.View);
        }
    }

    [[nodiscard]] bool IsDirty() const;   // any zone document dirty, or the manifest edited
    // Whether `file` is the world file, the world scene, or an open zone's scene.
    [[nodiscard]] bool HoldsFile(const std::filesystem::path& file) const;
    // The level's file, or the world file within its own folder, moved: it
    // lives there now. A zone's scene is the world's to move.
    void FileMoved(const std::filesystem::path& from, const std::filesystem::path& to);
    // `file`, one of its own, was rewritten to say the same: it is taken as read.
    void TakeFileAsRead(const std::filesystem::path& file);
    // Any file this world last read or wrote changed on disk since: the world
    // file, the world scene, or an open zone's scene.
    [[nodiscard]] bool IsExternallyModified() const;
    // Every edit forgotten without saving, for a world about to be closed.
    void DiscardChanges();

    // Id minting: random nonzero 64-bit, re-rolled on collision with any id
    // already in the manifest. Editor-side only by design; the engine mints
    // no random ids.
    [[nodiscard]] ZoneId MintZoneId();
    [[nodiscard]] GraphId MintGraphId();
    [[nodiscard]] DockId MintDockId();
    [[nodiscard]] LinkId MintLinkId();

    // Manifest edits go through verbs so the index rebuild and dirty flag cannot
    // be forgotten. Nothing writes Manifest() fields raw.
    ZoneId AddZone(GraphId graph, std::string name);        // mints id, empty SceneRef until first save
    GraphId AddGraph(std::string name);
    bool RenameZone(ZoneId zone, std::string name);
    bool SetZoneGraph(ZoneId zone, GraphId graph);
    bool SetZoneBounds(ZoneId zone, Aabb3d bounds, bool overridden = true);
    bool UseDerivedZoneBounds(ZoneId zone);
    bool RenameGraph(GraphId graph, std::string name);

    // Graph streaming overrides; nullopt clears the field back to inherited.
    bool SetGraphHopCount(GraphId graph, std::optional<int32_t> hopCount);
    bool SetGraphRadius(GraphId graph, std::optional<double> radius);
    bool SetGraphResidentCap(GraphId graph, std::optional<int32_t> cap);
    bool SetGraphNeighborLogicHops(GraphId graph, std::optional<int32_t> hops);

    // The world's and a graph's presentation layers; false when nothing changed.
    bool SetWorldPresentation(PresentationSettingsLayer presentation);
    bool SetGraphPresentation(GraphId graph, PresentationSettingsLayer presentation);

    // Explicit migration window for v1 manifests. Teleports have enough data
    // to become non-spatial world links. Geometric records have no plane
    // transform in the legacy format and remain unresolved instead of being
    // guessed. New-format saves refuse unresolved records.
    LegacyTransitionMigrationReport MigrateLegacyTransitions();
    // Explicitly reclassifies one legacy record (and its reciprocal record, if
    // present) as a non-spatial WorldLink. This is intentionally separate from
    // automatic migration because Doorway/Seam records normally require Docks.
    bool ConvertLegacyTransitionToTeleport(TransitionId transition);
    bool DiscardLegacyTransition(TransitionId transition);

    // Installs a whole manifest, reconciling everything derived from it: the
    // spatial index, the dirty flag, the selection and any open zone whose
    // header vanished, and the focus when the focused zone is gone. This is the
    // single transition an undoable manifest edit runs through, so a rolled-back
    // structural change cannot leave the session pointing at a zone that no
    // longer exists.
    void ApplyManifestSnapshot(WorldPartitionManifest manifest);

    // Refreshes derived zone bounds, then reruns validation. Manifest verbs
    // revalidate themselves; content edits (moving entities) call this
    // explicitly, and save runs it implicitly.
    void Revalidate();

    // Fires after the edited document changes: a zone focus change, a focus
    // switch to the world scene, or a wholesale replacement (new, open). Every
    // path that leaves a different document under the editing stack raises it,
    // so the workspace rebinds without the caller arranging it.
    std::function<void()> OnEditedDocumentChanged;

    // Fires immediately before the open documents are replaced wholesale (world
    // load, new world, level new and load), while every one of
    // them is still alive. Receivers must terminate anything that captured
    // document state: a preview entity or a captured mesh reverts here or not at
    // all. Validation runs first, so a rejected file never fires this.
    std::function<void()> OnWillReplaceDocuments;

    // Fires while the zone document UnloadZone removes is still alive: the
    // workspace cancels live edits staged in it, then clears the undo stack,
    // whose commands may reference any open zone document.
    std::function<void(ZoneId)> OnZoneUnloaded;

    // Fires after a save lands scene sources on disk and the open documents
    // placing them have re-projected: whatever else prepared from those
    // sources (the placement ghost, the previews) prepares afresh.
    std::function<void(std::span<const std::string>)> OnSourcesSaved;

private:
    // Each open zone document gets a unique RegistryId {NextRegistryIndex_++, 1},
    // starting at 2, never reused within a session, so a stale SelectableRef
    // can never alias a later-opened zone.
    struct OpenZone
    {
        std::unique_ptr<EditorDocument> Document;
        ZoneViewState View;
    };

    // What the user sidecar recorded as focused: a zone, or the world scene.
    struct SidecarFocus
    {
        ZoneId Zone;
        bool WorldScene = false;
    };

    [[nodiscard]] uint64_t MintRawId();
    void MarkManifestEdited();
    template <typename Value>
    bool SetGraphStreaming(GraphId graph, std::optional<Value> GraphStreamingConfig::*field,
                           std::optional<Value> value);
    void AssignSceneRefsForNewZones();
    void RunValidation();
    void ValidateLinksInHost();
    // Manifest, docks, gate bindings, scene refs and zone bounds: what only a
    // world has.
    void ValidateWorld(std::span<const AuthoredDockCookInput> docks, std::span<const AuthoredLinkCookInput> links,
                       std::span<const AuthoredApertureCookInput> apertures, bool collected);
    std::vector<DockId> ValidateDocks();
    // Recomputes each non-overridden coarse AABB from open Zone content.
    void RefreshDerivedZoneBounds();
    // A fresh world scene document with its own registry identity, loaded from
    // the manifest's WorldSceneRef when that resolves to a file.
    void CreateWorldSceneDocument();
    [[nodiscard]] std::string UserSidecarPath() const;
    void WriteUserSidecar() const;
    // Opens the zones the sidecar recorded and applies their visibility;
    // returns the recorded focus (invalid when absent or malformed).
    SidecarFocus ApplyUserSidecar();
    // Persists the outgoing world's sidecar and tears the world state down,
    // leaving no editable document behind. Callers install one.
    void CloseWorldState();
    // An empty document with the identity of the level's one zone. Identity is
    // given before content, so load into it after.
    [[nodiscard]] std::unique_ptr<EditorDocument> MakeLevelDocument();
    // Closes whatever is open and holds `level` as the one zone of a level
    // without a world, focused and validated.
    void OpenLevel(std::unique_ptr<EditorDocument> level);
    // The one-zone manifest names the level after its file.
    void NameLevelZone();
    // Runs OnWillReplaceDocuments if anything is listening. Every path that
    // destroys or replaces an open document calls this while it is still alive.
    void NotifyWillReplaceDocuments();
    // Runs OnEditedDocumentChanged if anything is listening.
    void NotifyEditedDocumentChanged();

    LoggingProvider& Logging_;
    UserState UserState_ = UserState::Sidecar;
    RuntimeAssets* Assets_ = nullptr;

    bool WorldMode_ = false;
    std::string WorldPath_;
    WorldPartitionManifest Manifest_;
    mutable WorldPartitionIndex Index_;
    mutable bool IndexDirty_ = true;
    bool WorldDirty_ = false;
    FileBaseline WorldBaseline_;
    std::vector<ContentRiskRecord> ValidationRecords_;
    std::unordered_map<std::uint64_t, std::vector<ApertureClaim>> ApertureClaims_;
    std::unordered_map<std::uint64_t, PersistentEntityId> LinkEntities_;

    ZoneId FocusZone_;
    ZoneId SelectedZone_;
    bool WorldSceneFocused_ = false;
    WorldViewSettings* ViewSettings_ = nullptr;
    std::unordered_map<ZoneId, OpenZone> OpenZones_;
    std::unique_ptr<EditorDocument> WorldScene_;

    std::vector<std::filesystem::path> ContentRoots_;
    uint16_t NextRegistryIndex_ = 2;
    std::mt19937_64 Rng_;
};
