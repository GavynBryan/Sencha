#pragma once

#include "EditorSceneComponentRules.h"
#include "brush/BrushMeshStore.h"
#include "document/CleanupGroups.h"
#include "scene_source/SceneComposition.h"
#include "scene_source/SceneSourceCache.h"
#include "scene_source/SceneSourceDocument.h"

#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

class AssetSystem;
class EditorScene;
class LoggingProvider;
class PersistentEntityIndex;
struct Registry;
struct IComponentSerializer;
struct SceneSerializationContext;

// What resolution and expansion of a document's instances reported. Empty when
// everything resolved; the cook refuses on anything here, the editor shows it
// and keeps working.
struct SceneProjectionDiagnostics
{
    std::string ResolveError; // cycle or unresolvable source: nothing expanded
    std::vector<std::string> MissingIds;
    std::vector<std::string> DanglingOverrides;
    std::vector<std::string> Composition;
    [[nodiscard]] bool Clean() const
    {
        return ResolveError.empty() && MissingIds.empty()
            && DanglingOverrides.empty() && Composition.empty();
    }
};

//=============================================================================
// SceneInstanceProjection
//
// The two directions between a document's instance placement records and the
// live entities they stand for: expanding the records into derived entities,
// and folding what happened to those entities back into the records.
//
// It owns only the projection's own state -- where sources resolve, what is
// currently projected, what the last expansion reported, and who wants to know
// when it changes. The registry, the scene and the records it works on belong
// to the document and are named explicitly at construction; nothing here
// decides anything about the document itself, dirty state included.
//=============================================================================
class SceneInstanceProjection
{
public:
    SceneInstanceProjection(Registry& registry,
                            EditorScene& scene,
                            SceneSourceDocument& records,
                            LoggingProvider& logging);

    // Null until the document is given an asset environment, which is the
    // brush-only path: no asset fields to resolve.
    void SetAssets(AssetSystem* assets) { Assets = assets; }

    // Where asset://... source references resolve on disk.
    void SetContentRoots(std::vector<std::filesystem::path> roots);
    [[nodiscard]] const std::vector<std::filesystem::path>& ContentRoots() const
    {
        return Roots;
    }

    [[nodiscard]] const SceneProjectionDiagnostics& Diagnostics() const
    {
        return Diagnostics_;
    }

    // Fired after every rebuild, once the new projection is live. Projected
    // entities are destroyed and recreated, so anything holding their handles
    // -- the workspace's selection, above all -- has to re-resolve, and this is
    // how it learns without the projection knowing who is listening.
    void SetObserver(std::function<void()> observer)
    {
        Observer = std::move(observer);
    }

    // The lazily built source lookup over ContentRoots().
    [[nodiscard]] SceneSourceCache& Sources();

    // Destroys the derived entities and expands the records again.
    void Rebuild();

    // Folds what happened to the projected entities back into the records: the
    // root's transform into the placement, member edits into sparse patches,
    // added and removed components, entities added beneath the projection, and
    // deletions into suppressions. Runs before every save and every
    // re-projection, so the records are always the authority at rest.
    void Harvest();

    // Records fresh ids for every instance path resolution reported missing (a
    // source that grew since the placement was recorded). True when it minted,
    // which is what makes it an authored change to the document.
    [[nodiscard]] bool MintMissingIds();

    // Drops everything: no derived entities are destroyed, so this is for a
    // document that is being replaced wholesale.
    void Reset();

    [[nodiscard]] bool DependsOnSource(std::string_view assetPath) const;
    [[nodiscard]] const std::vector<std::string>& ComposedFrom() const { return ComposedFrom_; }
    // Invalidates the named sources and re-projects if any of them mattered.
    bool ReloadSources(std::span<const std::string> assetPaths);

    // Made by the placed scene, below its root; not what was added to the placement here.
    [[nodiscard]] bool IsMember(EntityId entity) const;
    [[nodiscard]] bool IsInherited(EntityId entity) const;
    [[nodiscard]] bool IsRoot(EntityId entity) const;
    // The owning placement's id for a projected entity, root and added children
    // included; invalid outside any instance.
    [[nodiscard]] SceneInstanceId OwnerOf(EntityId entity) const;

    // The source's values for a projected member, as the shape a live entity
    // serializes to; null for a root, an added entity, or anything outside a
    // projection. This is what an override is measured against.
    [[nodiscard]] const Json5Value* BaselineOf(EntityId entity) const;
    // Hands `read` one of the source's components as raw bytes. The handles in
    // them live only during the call. False when the source has no such component.
    bool ReadBaselineComponent(EntityId entity, IComponentSerializer& serializer,
                               const std::function<void(std::span<const std::byte>)>& read);
    // Where each of an inherited entity's values comes from, before this
    // document's own changes; null for anything else.
    [[nodiscard]] const CompositionProvenance* InheritedProvenanceOf(EntityId entity) const;

    // The parent the document records for an entity: the one it has, or the one it waits for while no source has it.
    [[nodiscard]] PersistentEntityId ParentIdOf(EntityId entity) const;

    // Whether the document could be built from `candidate`'s scenes; when not, `error` says why.
    [[nodiscard]] bool CanBuildFrom(const SceneEnvelope& candidate, std::string_view ownPath, std::string& error);

    // The entities a placement contributed stop being derived and become plain
    // locals; the live entities are untouched.
    void Forget(SceneInstanceId instance);

    [[nodiscard]] bool Projects(PersistentEntityId id) const
    {
        return Elements.contains(id.Value);
    }

    // The cleanup group a projected brush names, one its source scene listed
    // under its own ids and the projection renumbered above the level's.
    [[nodiscard]] const CleanupGroup* FindImportedCleanupGroup(CleanupGroupId id) const;

private:
    // One expanded entity the projection owns, keyed by its persistent id.
    struct ProjectedElement
    {
        SceneElementPath Path;
        SceneInstanceId Instance;
        bool Root = false;
        // The placement's own added entity (D4): harvested back into the
        // add_entities record, never into a patch.
        bool Added = false;
        bool Inherited = false;
        // The entity's components as this document loaded them -- serializer
        // shape, post-override -- so a harvest diff sees only live edits.
        Json5Value Baseline;
        CompositionProvenance BaselineProvenance;
    };

    // An entity whose parent is not there to hang from: a source has it, or had it. It keeps its place under that
    // parent, and waits for it until it is moved or given another.
    struct WaitingEntity
    {
        PersistentEntityId Child;
        PersistentEntityId Parent;
        Transform3f Local = Transform3f::Identity();
    };

    // An added entity's brush while the entity is made again: its record cannot hold one.
    struct AddedBrush
    {
        BrushId Id;
        BrushRecord Record;
        bool Baked = false;
    };

    // The harvest's working state for one instance record, filled by the three
    // phases below in order.
    struct RecordHarvest
    {
        std::vector<std::pair<SceneElementPath, Json5Value>> Patches;
        std::vector<SceneAddedEntity> AddedEntities;
        std::vector<SceneElementPath> Suppressed;
        // Seen distinguishes "the projection produced this placement's root"
        // from "this record was never projected at all" -- a freshly placed
        // record, or one whose source failed to resolve. The harvest can only
        // speak about what the projection produced.
        bool RootSeen = false;
        bool RootAlive = false;
    };

    // One cleanup group a source scene lists, as the projection renumbered it.
    struct ImportedGroup
    {
        const Json5Value* Settings = nullptr; // identifies the source scene
        CleanupGroupId SourceId;
        CleanupGroup Group;
    };

    // The renumbered id of the group `element`'s brush names in its source;
    // zero, which cleans as Main, when the source does not list it.
    [[nodiscard]] std::optional<CleanupGroupId> ImportedGroupOf(const ResolvedSceneEntity& element);

    // Where an entity stands in the nearest entity above it that a source made.
    [[nodiscard]] Transform3f PlaceUnderSource(EntityId entity) const;
    void PlaceDirectlyUnderSource(Json5Value& components, EntityId entity, SceneSerializationContext& context);
    void Wait(WaitingEntity entity);
    void KeepBrush(EntityId entity);
    void RestoreBrush(EntityId entity, PersistentEntityId id);
    // Without the placements, which do not bear on what the scene may be built from.
    [[nodiscard]] std::optional<SceneCompositionResult> ResolveWith(const SceneEnvelope& envelope, std::string& error);

    // The rebuild itself, with the many early exits its diagnostics need.
    // Rebuild wraps it so the announcement has one home.
    void Expand();
    void DestroyProjected();
    // What there is to resolve: the records, with the document's own entities as they stand.
    [[nodiscard]] SceneSourceDocument ToCompose() const;
    // The document's own entities whose parent goes when the projection does.
    [[nodiscard]] std::vector<WaitingEntity> EntitiesUnderInherited() const;
    void CopyBrush(EntityId entity, std::string_view component, const Json5Value& value, const Json5Value* sidecar);
    void Instantiate(const ResolvedSceneEntity& element, std::optional<CleanupGroupId> imported,
                     SceneSerializationContext& context);
    void ParentProjected(std::span<const ResolvedSceneEntity> elements);
    // Puts each beneath its parent once the parent is there.
    void RehangEntities();
    [[nodiscard]] const WaitingEntity* WaitingEntryOf(EntityId entity) const;
    [[nodiscard]] Transform3f LocalOf(EntityId entity) const;
    [[nodiscard]] const ProjectedElement* ElementOf(EntityId entity) const;
    // The same for one a source made, which leaves out what was added to a placement.
    [[nodiscard]] const ProjectedElement* SourceElementOf(EntityId entity) const;
    [[nodiscard]] const ProjectedElement* SourceElementAbove(EntityId entity) const;
    [[nodiscard]] Json5Value SerializeSourceBaseline(
        const Json5Value& components, SceneSerializationContext& context);
    void HarvestProjectedElements(
        const PersistentEntityIndex& index,
        std::unordered_map<std::uint64_t, RecordHarvest>& byInstance);
    // Returns what no longer stands beneath a placement.
    [[nodiscard]] std::vector<std::uint64_t> HarvestAddedEntities(
        std::unordered_map<std::uint64_t, RecordHarvest>& byInstance);
    void HarvestInherited(const PersistentEntityIndex& index);
    [[nodiscard]] std::optional<Json5Value> PatchFromBaseline(const Json5Value& baseline, const Json5Value& live) const;
    void FoldHarvestsIntoRecords(
        const PersistentEntityIndex& index,
        std::unordered_map<std::uint64_t, RecordHarvest>& byInstance);

    Registry& Registry_;
    EditorScene& Scene;
    SceneSourceDocument& Records;
    LoggingProvider& Logging;
    AssetSystem* Assets = nullptr;
    EditorSceneComponentRules Rules;

    std::vector<std::filesystem::path> Roots;
    std::unique_ptr<SceneSourceCache> Sources_;
    std::unordered_map<std::uint64_t, ProjectedElement> Elements;
    std::unordered_map<std::uint64_t, AddedBrush> AddedBrushes;
    std::vector<WaitingEntity> Waiting;
    std::vector<ImportedGroup> ImportedGroups;
    SceneProjectionDiagnostics Diagnostics_;
    std::vector<std::string> ComposedFrom_;
    std::function<void()> Observer;
};
