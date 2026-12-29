#pragma once

#include "EntitySnapshot.h"
#include "CleanupGroups.h"
#include "EditorScene.h"
#include "SceneInstanceProjection.h"

#include "project/FileBaseline.h"
#include "scene_source/SceneComposition.h"
#include "scene_source/SceneSourceCache.h"
#include "scene_source/SceneSourceDocument.h"

#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>
#include <render/PresentationSettings.h>
#include <world/registry/Registry.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <functional>
#include <unordered_map>
#include <unordered_set>

class LoggingProvider;
class AssetSystem;
class AssetRegistry;
class MaterialCache;
class StaticMeshCache;
class TextureCache;
struct RuntimeAssets;
struct IComponentSerializer;

class PersistentEntityIndex;
[[nodiscard]] std::uint64_t NextDocumentInstance();

class EditorDocument
{
public:
    // The logger is always present (a sink-less LoggingProvider is a silent
    // no-op, which is how headless cooks and tests run), so the document always
    // serializes through a SceneSerializationContext: one path, no "is logging
    // wired yet" branch. The asset system is the separately-optional half.
    explicit EditorDocument(LoggingProvider& logging);

    // Binds the engine asset system the document serializes through (one pipeline,
    // shared with the cook and runtime): StaticMeshComponent and other asset-handle
    // fields round-trip handle<->asset:// path through this. Also points the
    // document World at the asset stores, so an authored handle stays retained
    // while the component carries it. Until set, the context carries a null
    // asset system, which is the brush-only path (no asset fields to resolve).
    void SetAssetEnvironment(RuntimeAssets& assets);
    // The gameplay tags content declares by now; those declared before stay.
    void DeclareContentTags(RuntimeAssets& assets);

    // The shared asset system and its registry, for tooling that resolves asset
    // refs (the inspector's asset-field picker). Null until SetAssetEnvironment.
    [[nodiscard]] AssetSystem* GetAssetSystem() const { return Assets; }
    [[nodiscard]] const AssetRegistry* GetAssetCatalog() const { return Catalog; }
    // The meshes StaticMesh handles name, for tooling that reads their bounds.
    // Null until SetAssetEnvironment, and in a host without meshes.
    [[nodiscard]] const StaticMeshCache* GetStaticMeshes() const { return Meshes; }
    // Null until SetAssetEnvironment.
    [[nodiscard]] const MaterialCache* GetMaterials() const { return Materials; }
    // Null until SetAssetEnvironment, and in a host without textures.
    [[nodiscard]] const TextureCache* GetTextures() const { return Textures; }

    // Hands the document its registry identity (WorldDocument assigns each open
    // zone document a unique, never-reused RegistryId so a stale SelectableRef
    // cannot alias a later-opened zone). Callable only while the document is
    // empty: entities already created would carry the old identity.
    void SetRegistryIdentity(RegistryId id, ZoneId zone);

    [[nodiscard]] std::string_view GetDisplayName() const;
    [[nodiscard]] bool IsDirty() const;
    // The file changed on disk since this document last read or wrote it.
    [[nodiscard]] bool IsExternallyModified() const;
    bool Save();
    bool SaveAs(std::string_view path);
    bool Load(std::string_view path, std::string* error = nullptr);
    void New();

    // Where asset://... source references resolve on disk. Set before Load on
    // any document that may hold scene instances; a document with none never
    // consults them.
    // Also reads the project's level conventions, whose open-face material
    // decides which volume faces get no wall.
    void SetContentRoots(std::vector<std::filesystem::path> roots);
    [[nodiscard]] const std::vector<std::filesystem::path>& ContentRoots() const
    {
        return Projection.ContentRoots();
    }

    // What resolution and expansion of this document's instances reported.
    using ProjectionDiagnostics = SceneProjectionDiagnostics;
    [[nodiscard]] const ProjectionDiagnostics& GetProjectionDiagnostics() const
    {
        return Projection.Diagnostics();
    }

    // Destroys the derived instance entities and expands the instance records
    // again. Load runs it; an explicit call re-projects after a record or
    // source change.
    void RebuildSceneProjection() { Projection.Rebuild(); }

    // Fired whenever entities were destroyed or recreated under their handles:
    // after every projection rebuild and every change set applied. Anything
    // holding handles -- the workspace's selection, above all -- re-resolves.
    void SetHandleObserver(std::function<void()> observer)
    {
        Projection.SetObserver(observer);
        HandleObserver = std::move(observer);
    }
    void AnnounceHandlesChanged() const
    {
        if (HandleObserver)
            HandleObserver();
    }

    // ── Scene instances ─────────────────────────────────────────────────────

    // Whether `source` can be placed here: it resolves, and it is not this
    // document's own source. `error` says why not.
    [[nodiscard]] bool CanPlaceSceneSource(std::string_view source, std::string* error = nullptr);
    // Places `source` (asset://...sscene) at `placement`, minting the instance
    // id and an id for every entity the source contributes, and projects it.
    // Returns the invalid id with `error` set when CanPlaceSceneSource refuses
    // it. An authoring act: the document is dirty afterwards.
    SceneInstanceId PlaceSceneInstance(std::string source,
                                       const Transform3f& placement,
                                       PersistentEntityId parent = {},
                                       std::string* error = nullptr);
    // As above for several placements of one source, projected once. All of them, or none.
    std::vector<SceneInstanceId> PlaceSceneInstances(const std::string& source,
                                                     std::span<const Transform3f> placements,
                                                     PersistentEntityId parent = {},
                                                     std::string* error = nullptr);
    // Re-adds previously captured records verbatim -- the redo half of a
    // placement command, which is what keeps minted ids stable across
    // undo/redo. Skips an id that is already placed; projected once.
    void RestoreSceneInstances(std::span<const SceneInstanceRecord> records);
    // Removes the placement and its projection. The removed record, harvested
    // up to the moment of removal, lands in `removed` for the undo to restore.
    bool RemoveSceneInstance(SceneInstanceId id, SceneInstanceRecord* removed = nullptr);
    // As above for several, projected once.
    void RemoveSceneInstances(std::span<const SceneInstanceId> ids);
    // Severs the link: every entity the placement contributed becomes a plain
    // local entity of this document, nested content flattened, and the record
    // is gone. The captured record is the undo's rebuild input.
    bool BreakSceneInstance(SceneInstanceId id, SceneInstanceRecord* broken = nullptr);

    [[nodiscard]] const SceneInstanceRecord* FindSceneInstance(SceneInstanceId id) const;
    // A derived, non-root member of a placement: editable in place, not
    // restructurable -- reparenting it out has no override to land in.
    [[nodiscard]] bool IsSceneInstanceMember(EntityId entity) const
    {
        return Projection.IsMember(entity);
    }
    [[nodiscard]] bool IsSceneInstanceRoot(EntityId entity) const
    {
        return Projection.IsRoot(entity);
    }
    [[nodiscard]] bool IsInherited(EntityId entity) const { return Projection.IsInherited(entity); }
    [[nodiscard]] bool IsSourced(EntityId entity) const
    {
        return Projection.IsMember(entity) || Projection.IsInherited(entity);
    }
    // The source path of the placement the entity belongs to, empty for
    // entities outside any projection.
    [[nodiscard]] std::string SceneInstanceSourceOf(EntityId entity) const;

    // The owning placement's id for a projected entity, root and added
    // children included; invalid outside any instance. This is the identity
    // the cook stamps on expanded members: the outermost placement, because
    // an inner instance id repeats across two placements of the same source
    // and could not address one group.
    [[nodiscard]] SceneInstanceId SceneInstanceOwnerOf(EntityId entity) const
    {
        return Projection.OwnerOf(entity);
    }

    // The source's serialized components for a projected member -- what "no
    // override" looks like -- or null for locals, instance roots (their
    // transform IS the placement), and the placement's own added entities
    // (their source is themselves).
    [[nodiscard]] const Json5Value* ProjectionBaselineOf(EntityId entity) const
    {
        return Projection.BaselineOf(entity);
    }

    // SceneInstanceProjection::ReadBaselineComponent. Not a per-frame call: it
    // builds the value on a scratch entity.
    bool ReadBaselineComponent(EntityId entity, IComponentSerializer& serializer,
                               const std::function<void(std::span<const std::byte>)>& read)
    {
        return Projection.ReadBaselineComponent(entity, serializer, read);
    }
    [[nodiscard]] const CompositionProvenance* InheritedProvenanceOf(EntityId entity) const
    {
        return Projection.InheritedProvenanceOf(entity);
    }

    // Whether this document's placements reach `assetPath` -- directly, as a
    // nested source its resolve had to read, or as a record whose resolve
    // failed (a broken source that later saves valid must still trigger the
    // dependent). The saver asks this before ordering a re-projection.
    [[nodiscard]] bool DependsOnSource(std::string_view assetPath) const
    {
        return Projection.DependsOnSource(assetPath);
    }

    // Whether a source it placed has changed on disk since it was read.
    [[nodiscard]] bool SourcesChangedOnDisk() { return Projection.Sources().ChangedOnDisk(); }

    // Forgets the given sources' cached parses and re-projects once, when
    // any of them is one this document depends on; false means none were and
    // nothing happened. The explicit half of source invalidation (§3):
    // timestamps alone can miss a same-second rewrite.
    bool ReloadDependentSources(std::span<const std::string> assetPaths)
    {
        return Projection.ReloadSources(assetPaths);
    }

    // This document's own identity as a source reference: the asset:// path
    // its file is known by under the content roots, or empty for an unsaved
    // document or one outside them.
    [[nodiscard]] std::string SourceAssetPath() const;
    // What to call it: its place in the project, or its whole path when it is in none.
    [[nodiscard]] std::string PlaceInProject() const;
    [[nodiscard]] bool IsAbstract() const { return Retained_.Abstract; }
    [[nodiscard]] const SceneEnvelope& GetEnvelope() const { return Retained_; }
    // Another base or fragment destroys and makes again every entity the document inherits or places.
    void SetEnvelope(const SceneEnvelope& envelope);
    // Whether this document's entities and `candidate`'s scenes compose, and none of those is built from this one.
    [[nodiscard]] bool CanBuildFrom(const SceneEnvelope& candidate, std::string& error);
    [[nodiscard]] const std::vector<std::string>& ComposedFrom() const { return Projection.ComposedFrom(); }

    // Records fresh ids for every instance path resolution reported missing
    // (a source that grew since the placement was recorded), then re-projects.
    // An authoring act: marks the document dirty. Never called by loads or
    // cooks -- a cook that minted would bake ids the source never recorded.
    void MintMissingInstanceIds();

    // In-memory serialization to and from .sscene text. Save and Load are the
    // file-backed wrappers. Known component values always come from live
    // document state; everything this build does not know -- unknown
    // components, unknown fields, comments, instance records -- is carried
    // through the retained source, so a round trip loses nothing it did not
    // deliberately change.
    [[nodiscard]] std::string ToSceneText();
    bool LoadFromSceneText(std::string_view text, std::string* error = nullptr);

    // Captures an entity's full persistent state (every registered component via
    // the serializer registry, plus the brush sidecar mesh and view flags) so a
    // deletion can be undone. RestoreEntity recreates it and returns the new id
    // (a fresh generational handle: the original index/generation is not reused).
    // With freshMesh, a captured brush mesh is given a NEW BrushId instead of
    // re-seating at the source's id: required when the source is still alive (a
    // duplicate), so the two entities don't share one mesh. Undo-of-delete keeps
    // the default (freshMesh == false) to preserve stable ids.
    [[nodiscard]] EntitySnapshot CaptureEntity(EntityId entity) const;
    EntityId RestoreEntity(const EntitySnapshot& snapshot, bool freshMesh = false);

    // Makes a live entity what `snapshot` records, in place: its handle, its
    // children and its persistent id stay, which a destroy and restore would
    // not keep.
    void OverwriteEntity(EntityId entity, const EntitySnapshot& snapshot);

    // Deep copy of a live entity (capture + restore with a fresh brush mesh). The
    // one "clone a live entity" primitive; the duplicate command and the drag
    // preview both go through here.
    EntityId DuplicateEntity(EntityId source);

    // Captures one component's persistent state as JSON (asset fields as stable
    // paths), and restores it onto the same entity. Used to make component removal
    // undoable: capture, then the serializer's typed Remove releases asset refs;
    // restore re-resolves the paths on undo. Same round-trip as scene save/load.
    [[nodiscard]] JsonValue CaptureComponent(EntityId entity,
                                             const IComponentSerializer& serializer) const;
    bool RestoreComponent(EntityId entity, IComponentSerializer& serializer,
                          const JsonValue& snapshot);

    [[nodiscard]] bool HasFilePath() const;
    // Its file moved, unchanged: it lives there now.
    void MoveTo(std::string path) { FilePath = std::move(path); }
    // Its file was rewritten to say the same: what is there now is what it read.
    void TakeFileAsRead() { Baseline.Record(FilePath); }

    void MarkDirty(bool dirty = true);
    // Moves on every authored mutation: two readings that agree saw the same
    // document. Loads and saves leave it alone.
    [[nodiscard]] std::uint64_t Revision() const { return Revision_; }
    // Which document this is, for as long as the process runs: minted once per
    // document and never reused, so one that replaced it is never mistaken for it.
    [[nodiscard]] std::uint64_t Instance() const { return Instance_; }
    // Owner hook for derived editor state (world validation). It is invoked only
    // for authored mutations, never for load/save clearing dirty state.
    std::function<void()> OnEdited;
    [[nodiscard]] EditorScene& GetScene();
    [[nodiscard]] const EditorScene& GetScene() const;
    [[nodiscard]] const Registry& GetRegistry() const;

    // Document-wide fallback material applied to any face that carries no explicit
    // one (a fresh brush is never "no material"). A document setting. (04-§2)
    [[nodiscard]] const AssetRef& GetDefaultMaterial() const;
    void SetDefaultMaterial(AssetRef material);

    // The scene's layer of presentation settings; set through MakeSetPresentationCommand.
    [[nodiscard]] const PresentationSettingsLayer& GetPresentation() const;
    void SetPresentation(PresentationSettingsLayer presentation);

    // The cleanup groups its brushes name; set through MakeSetCleanupGroupsCommand.
    [[nodiscard]] const CleanupGroups& GetCleanupGroups() const { return CleanupGroups_; }
    void SetCleanupGroups(CleanupGroups groups) { CleanupGroups_ = std::move(groups); }
    // A group its brushes name: the level's own, or one an instanced scene brought.
    [[nodiscard]] const CleanupGroup* FindCleanupGroup(CleanupGroupId id) const
    {
        const CleanupGroup* own = CleanupGroups_.Find(id);
        return own != nullptr ? own : Projection.FindImportedCleanupGroup(id);
    }
    // Brushes of `entities` that name an imported group name the level group of that name instead,
    // listed when the level has none. The caller restores GetCleanupGroups() to undo it.
    void OwnCleanupGroups(std::span<const EntityId> entities);

private:
    // `id` as a level-owned brush may save it: an imported group becomes the level group of that
    // name, or none when the level has no such group.
    [[nodiscard]] CleanupGroupId LevelCleanupGroupFor(CleanupGroupId id) const;
    // Builds the document's current source form: live values merged over the
    // retained source's trivia and unknowns. ToSceneText renders it; Save also
    // scans it for unresolved asset references before writing.
    [[nodiscard]] SceneSourceDocument BuildSceneSource() const;
    [[nodiscard]] Json5Value WriteBrushMeshes(std::vector<BrushId> ids) const;
    // A reference as the catalog knows its asset now (AssetRegistry::Current):
    // saved with its id, loaded at the asset's current path.
    [[nodiscard]] AssetRef Current(AssetRef ref) const;
    [[nodiscard]] BrushRecord CurrentMaterials(BrushRecord record) const;
    // The scenes it extends, includes and places as the project's files know
    // them now: named by their ids on save, found by them on load.
    void SettleSources(SceneSourceDocument& document) const;
    void ReportUnresolvedRefs(const std::vector<SceneSourceEntity>& entities, std::string_view when) const;
    void ReportUndeclaredTags() const;

    std::string FilePath;
    FileBaseline Baseline;
    bool Dirty = false;
    std::uint64_t Revision_ = 0;
    std::uint64_t Instance_ = NextDocumentInstance();
    Registry Registry_;
    EditorScene Scene;
    // What the file said that the live registry does not model: unknown
    // components and fields, comments, instance records, root members from a
    // newer build. Loaded with the document, consulted on every save.
    SceneSourceDocument Retained_;

    AssetRef DefaultMaterial{ AssetType::Material, "asset://materials/dev/gray.smat" };
    PresentationSettingsLayer Presentation;
    CleanupGroups CleanupGroups_;

    // Always present (constructor-injected). The asset system and catalog are
    // non-owning and optional: null until SetAssetEnvironment (brush-only).
    LoggingProvider& Logging;
    AssetSystem* Assets = nullptr;
    AssetRegistry* Catalog = nullptr;
    const StaticMeshCache* Meshes = nullptr;
    const MaterialCache* Materials = nullptr;
    const TextureCache* Textures = nullptr;

    // Declared last: it names Registry_, Scene, Retained_ and Logging, so all
    // four have to exist before it is constructed.
    SceneInstanceProjection Projection{ Registry_, Scene, Retained_, Logging };
    std::function<void()> HandleObserver;
};
