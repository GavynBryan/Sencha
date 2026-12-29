#include "EditorDocument.h"

#include <assets/runtime/ContentVocabulary.h>

#include <atomic>

#include "brush/BrushMeshSerialization.h"
#include "brush/BrushModifierSerialization.h"
#include "BrushComponents.h"
#include "EntityNameComponent.h"

#include "project/ProjectFiles.h"
#include "scene_source/Json5Convert.h"

#include <app/EngineVocabulary.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/WorldVocabulary.h>
#include <core/assets/AssetRefCodec.h>
#include <core/serialization/JsonArchive.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/MovementRegistration.h>
#include <world/serialization/IComponentSerializer.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/serialization/SceneSerializer.h>
#include <world/ComponentRegistrar.h>
#include <world/WorldComponentRegistration.h>
#include <world/transform/TransformComponents.h>

#include <fstream>
#include <algorithm>
#include <sstream>
#include <unordered_map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "DocumentSerialization.h"

namespace
{
    // Collects every asset:// string anywhere in a component subtree,
    // shape-agnostic: a bare path value or a path nested in an {id, path} ref
    // both surface, with no per-type knowledge.
    // Comments matched onto the regenerated values by member name, recursively.
    // Values are entirely the fresh side's; only trivia crosses.
    void CarryTrivia(Json5Value& fresh, const Json5Value& retained)
    {
        fresh.LeadingComments = retained.LeadingComments;
        fresh.TrailingComments = retained.TrailingComments;
        if (fresh.IsObject() && retained.IsObject())
            for (Json5Value::Member& member : fresh.Members)
                if (const Json5Value* match = retained.Find(member.first))
                    CarryTrivia(member.second, *match);
    }

    // The retention contract for one entity's components on save. Fresh values
    // are authoritative for everything a serializer owns; the retained subtree
    // contributes comments everywhere, unknown components wholesale (retired
    // ones excepted), and unknown top-level fields inside known components. A
    // retained member whose name a serializer DOES own but which is absent
    // from fresh was removed or omitted by the serializer, and resurrecting its
    // stale value would hand the document a second authority -- it is dropped.
    void MergeRetainedComponents(Json5Value& fresh, const Json5Value& retained)
    {
        if (!retained.IsObject())
            return;

        for (Json5Value::Member& member : fresh.Members)
        {
            const Json5Value* match = retained.Find(member.first);
            if (match == nullptr)
                continue;
            CarryTrivia(member.second, *match);

            // Unknown top-level fields of a known component ride along.
            const IComponentSerializer* serializer =
                EditorSceneSerializers().FindByJsonKey(member.first);
            if (serializer == nullptr || !member.second.IsObject()
                || !match->IsObject())
            {
                continue;
            }
            const std::span<const RuntimeField> fields = serializer->RuntimeFields();
            for (const Json5Value::Member& retainedField : match->Members)
            {
                if (member.second.Find(retainedField.first) != nullptr)
                    continue;
                const bool known = std::any_of(fields.begin(), fields.end(),
                    [&](const RuntimeField& field)
                    { return field.Name == retainedField.first; });
                if (!known)
                    member.second.Members.push_back(retainedField);
            }
        }

        for (const Json5Value::Member& retainedMember : retained.Members)
        {
            if (fresh.Find(retainedMember.first) != nullptr)
                continue;
            if (retainedMember.first == "persistent_id")
                continue; // superseded by record-level identity
            if (EditorSceneSerializers().FindByJsonKey(retainedMember.first) != nullptr)
                continue; // known component, removed from the entity
            if (IsRetiredComponent(retainedMember.first))
                continue; // dropped when the scene loaded
            fresh.Members.push_back(retainedMember);
        }
    }
} // namespace

EditorDocument::EditorDocument(LoggingProvider& logging)
    : Registry_()
    , Scene(Registry_)
    , Logging(logging)
{
    Registry_.Id = { 2, 1 };
    Registry_.Kind = RegistryKind::Transient;
    Registry_.Zone = ZoneId{};

    Registry_.Components.AddResource<ActiveCameraService>();

    // The document resolves authored identity the same way the runtime does, so
    // a stable id can be turned back into the entity holding it. The component's
    // own traits populate this; without the resource they are inert and every
    // lookup by persistent id is impossible.
    Registry_.Components.AddResource<PersistentEntityIndex>();

    // Component registration must happen before any entity is created.
    World& world = Registry_.Components;
    // Where a thing is, what it hangs off, and what it is called across a save,
    // through the same registrar the runtime composes from. Several of these
    // are pure-runtime columns the document never serializes -- parentage
    // persists as part of the scene's hierarchy, the world transform is
    // recomputed from it, the pose history is presentation -- but a document
    // that knows a smaller vocabulary than the runtime builds a smaller entity
    // from the same file, which is the discrepancy this avoids: a component's
    // owed set is provisioned only for what the world actually registered.
    ComponentRegistrar registrar(world);
    RegisterWorldComponents(registrar);
    world.RegisterComponent<BrushComponent>();
    world.RegisterComponent<BakedBrushComponent>();
    world.RegisterComponent<CameraComponent>();
    world.RegisterComponent<EntityNameComponent>();

    // Register storage for every serializer the registry knows — engine, editor,
    // and any game module loaded at startup — so game components are available
    // (and inspectable/addable) before any entity exists. Idempotent.
    for (const auto& serializer : EditorSceneSerializers().Entries())
        serializer->RegisterStorage(Registry_);

    // Storage is only half of what a loaded component needs. Tags, attributes,
    // abilities, and locomotion modes are named in content and resolved against
    // the registries that define them, so a document without those cannot read
    // back what it wrote. This installs the engine's own vocabulary; a loaded
    // game module adds its names to the same registries.
    RegisterMovement(world);
    InstallEveryKitVocabulary(world);
    // Declarations only: no dispatcher, so nothing a module declares can run.
    InstallAuthoredVocabulary(world);
    (void)InstallEngineVocabulary(world);
    InstallEditorModuleVocabulary(world);
    world.GetResource<GameplayTagRegistry>().KeepUndeclaredReads();
    for (const std::string& error : AuthoredInstallationErrors(world))
        Logging.GetLogger<EditorDocument>().Error("vocabulary: {}", error);
}

std::uint64_t NextDocumentInstance()
{
    static std::atomic<std::uint64_t> next{ 1 };
    return next.fetch_add(1, std::memory_order_relaxed);
}

void EditorDocument::SetContentRoots(std::vector<std::filesystem::path> roots)
{
    Projection.SetContentRoots(std::move(roots));
}

void EditorDocument::SetAssetEnvironment(RuntimeAssets& assets)
{
    Assets = &assets.Assets;
    Catalog = &assets.Registry;
    Meshes = assets.StaticMeshes.get();
    Materials = &assets.Materials;
    Textures = assets.Textures.get();
    Projection.SetAssets(Assets);

    // Without the stores an authored handle would not hold its asset: the load
    // lets go of its reference, and the document then saves a handle that
    // names nothing.
    Registry_.Components.SetResource(assets.Assets.Stores());

    // The names content declares, so the document reads back what it names.
    std::vector<std::string> errors;
    DeclareContentVocabulary(assets, Registry_.Components, ContentVocabularyReload::Once, errors);
    for (const std::string& error : errors)
        Logging.GetLogger<EditorDocument>().Error("content vocabulary: {}", error);
}

void EditorDocument::DeclareContentTags(RuntimeAssets& assets)
{
    std::vector<std::string> errors;
    ::DeclareContentTags(assets, Registry_.Components.GetResource<GameplayTagRegistry>(), errors);
    for (const std::string& error : errors)
        Logging.GetLogger<EditorDocument>().Error("content tags: {}", error);
}

void EditorDocument::SetRegistryIdentity(RegistryId id, ZoneId zone)
{
    assert(Registry_.Components.EntityCount() == 0
           && "SetRegistryIdentity: document must be empty");
    Registry_.Id = id;
    Registry_.Zone = zone;
}

std::string_view EditorDocument::GetDisplayName() const
{
    return FilePath.empty() ? std::string_view("Untitled") : std::string_view(FilePath);
}

bool EditorDocument::IsDirty() const
{
    return Dirty;
}

AssetRef EditorDocument::Current(AssetRef ref) const
{
    return Catalog != nullptr ? Catalog->Current(std::move(ref)) : ref;
}

void EditorDocument::SettleSources(SceneSourceDocument& document) const
{
    // Many placements of one source settle it once.
    std::unordered_map<std::string, AssetRef> settled;
    const auto settle = [&](std::string& path, AssetId& id) {
        const std::string key = AssetIdToString(id) + path;
        auto found = settled.find(key);
        if (found == settled.end())
            found = settled.emplace(key, CurrentInProject(Projection.ContentRoots(), AssetRef{ AssetType::Scene, path, id }))
                        .first;
        path = found->second.Path;
        id = found->second.Id;
    };
    if (!document.Extends.empty())
        settle(document.Extends, document.ExtendsId);
    for (SceneFragmentInclude& include : document.Includes)
        settle(include.Fragment, include.FragmentId);
    for (SceneInstanceRecord& instance : document.Instances)
        settle(instance.Source, instance.SourceId);
}

void EditorDocument::ReportUnresolvedRefs(const std::vector<SceneSourceEntity>& entities, std::string_view when) const
{
    if (Catalog == nullptr)
        return;
    std::size_t missing = 0;
    Logger& log = Logging.GetLogger<EditorDocument>();
    for (const SceneSourceEntity& record : entities)
        for (const AssetRef& ref : CollectAssetRefs(Json5ToJson(record.Components)))
            if (!Catalog->Contains(Current(ref).Path))
            {
                log.Warn("asset reference '{}' is unresolved ({})", ref.Path, when);
                ++missing;
            }
    if (missing > 0)
        log.Warn("{}: {} unresolved asset reference(s)", when, missing);
}

void EditorDocument::ReportUndeclaredTags() const
{
    const GameplayTagRegistry* tags = Registry_.Components.TryGetResource<GameplayTagRegistry>();
    // Without assets it has not been told what content declares.
    if (Catalog == nullptr || tags == nullptr)
        return;
    // One with an undeclared tag below it is there for that one, whose declaration covers both.
    const auto undeclared = [tags](GameplayTagId tag) { return !tags->IsDeclared(tag); };
    for (GameplayTagId tag{ 1 }; tag.Value <= tags->Size(); ++tag.Value)
        if (undeclared(tag) && std::ranges::none_of(tags->GetChildren(tag), undeclared))
            Logging.GetLogger<EditorDocument>().Warn("gameplay tag '{}' is declared nowhere, so the game drops it",
                                                     tags->GetName(tag));
}

BrushRecord EditorDocument::CurrentMaterials(BrushRecord record) const
{
    for (BrushFace& face : record.Mesh.Faces)
        if (face.Material.Material.IsValid())
            face.Material.Material = Current(std::move(face.Material.Material));
    return record;
}

SceneSourceDocument EditorDocument::BuildSceneSource() const
{
    SceneSourceDocument out;
    static_cast<SceneEnvelope&>(out) = Retained_;
    out.InheritedPatches = Retained_.InheritedPatches;
    out.Instances = Retained_.Instances;
    SettleSources(out);
    // Without a base, a parent that is not here can never come back.
    const auto lasting = [this](PersistentEntityId parent) {
        return !Retained_.Extends.empty() || Scene.EntityWithPersistentId(parent).IsValid() ? parent : PersistentEntityId{};
    };
    for (SceneInstanceRecord& instance : out.Instances)
        instance.Parent = lasting(instance.Parent);
    out.UnknownRoot = Retained_.UnknownRoot;
    out.LeadingComments = Retained_.LeadingComments;
    out.TrailingComments = Retained_.TrailingComments;
    out.EndComments = Retained_.EndComments;

    // Settings: retained members carried, the ones this build owns refreshed.
    out.Settings = Retained_.Settings.IsObject() ? Retained_.Settings
                                                 : Json5Value::MakeObject();
    std::erase_if(out.Settings.Members,
        [](const Json5Value::Member& member)
        { return member.first == "default_material" || member.first == "presentation"
                 || member.first == "cleanup_groups"; });
    if (DefaultMaterial.IsValid())
        out.Settings.Members.emplace_back("default_material",
                                          Json5FromJson(AssetRefToJson(Current(DefaultMaterial))));
    if (!Presentation.IsEmpty())
        out.Settings.Members.emplace_back("presentation",
                                          Json5FromJson(WritePresentationSettingsLayer(Presentation)));
    if (!CleanupGroups_.Groups.empty())
        out.Settings.Members.emplace_back("cleanup_groups", Json5FromJson(WriteCleanupGroups(CleanupGroups_)));


    std::unordered_map<std::uint64_t, const SceneSourceEntity*> retainedById;
    for (const SceneSourceEntity& entity : Retained_.Entities)
        retainedById.emplace(entity.Id.Value, &entity);

    SceneSerializationContext context(Logging, Assets);
    const World& world = Registry_.Components;
    // Only meshes the written entities reference: projection copies and other
    // strays must not accrete in the sidecar save over save.
    std::vector<BrushId> savedMeshes;
    for (EntityId entity : Scene.GetAllEntities())
    {
        const auto* id = world.TryGet<PersistentIdComponent>(entity);
        if (id == nullptr || !id->Id.IsValid())
            continue; // untracked interlopers have no place in the file
        // Derived projection entities live in their instance records, and so
        // does what was added beneath them.
        if (Projection.Projects(id->Id))
            continue;

        SceneSourceEntity record;
        record.Id = id->Id;
        record.Parent = lasting(Projection.ParentIdOf(entity));
        record.Hidden = !Scene.IsEntityVisible(entity);
        record.Locked = Scene.IsEntityLocked(entity);
        if (const BrushComponent* brush = Scene.TryGetBrush(entity))
            savedMeshes.push_back(brush->Id);
        else if (const BakedBrushComponent* baked = Scene.TryGetBakedBrush(entity))
            savedMeshes.push_back(baked->Source);

        Json5Value fresh = SerializeEntityComponents(entity, Registry_, context);
        if (Json5Value* cook = fresh.FindMutable("brush_cook"))
            if (Json5Value* group = cook->FindMutable("group"); group != nullptr && group->IsNumber())
                group->Number = LevelCleanupGroupFor(CleanupGroupId{ static_cast<std::uint32_t>(group->Number) }).Value;

        if (const auto retained = retainedById.find(id->Id.Value);
            retained != retainedById.end())
        {
            MergeRetainedComponents(fresh, retained->second->Components);
            record.LeadingComments = retained->second->LeadingComments;
        }
        record.Components = std::move(fresh);
        out.Entities.push_back(std::move(record));
    }
    out.BrushMeshes = WriteBrushMeshes(std::move(savedMeshes));
    return out;
}

Json5Value EditorDocument::WriteBrushMeshes(std::vector<BrushId> ids) const
{
    if (ids.empty())
        return {};
    // Two entities may share one mesh (RestoreEntity keeps a restored brush on
    // its shared id); the file gets each mesh once.
    std::ranges::sort(ids, {}, &BrushId::Value);
    const auto repeated = std::ranges::unique(ids, {}, &BrushId::Value);
    ids.erase(repeated.begin(), repeated.end());
    Json5Value meshes = Json5Value::MakeObject();
    for (const BrushId id : ids)
        if (const BrushRecord* record = Scene.GetBrushMeshStore().FindRecord(id))
            meshes.Members.emplace_back(std::to_string(id.Value), Json5FromJson(BrushRecordToJson(CurrentMaterials(*record))));
    return meshes;
}

CleanupGroupId EditorDocument::LevelCleanupGroupFor(CleanupGroupId id) const
{
    if (!IsImportedCleanupGroup(id))
        return id;
    const CleanupGroup* imported = Projection.FindImportedCleanupGroup(id);
    const CleanupGroup* named = imported != nullptr ? CleanupGroups_.FindByName(imported->Name) : nullptr;
    return named != nullptr ? named->Id : CleanupGroupId{};
}

void EditorDocument::OwnCleanupGroups(std::span<const EntityId> entities)
{
    World& world = Registry_.Components;
    if (!world.IsRegistered<BrushCookSettings>())
        return;
    for (const EntityId entity : entities)
    {
        BrushCookSettings* cook = world.TryGet<BrushCookSettings>(entity);
        if (cook == nullptr || cook->Cleanup != BrushCleanup::Group || !IsImportedCleanupGroup(cook->Group))
            continue;
        const CleanupGroup* imported = Projection.FindImportedCleanupGroup(cook->Group);
        cook->Group = imported != nullptr ? CleanupGroups_.IdOfNamed(*imported) : CleanupGroupId{};
    }
}

std::string EditorDocument::ToSceneText()
{
    Projection.Harvest();
    return WriteSceneSource(BuildSceneSource());
}

bool EditorDocument::LoadFromSceneText(std::string_view text, std::string* error)
{
    // Destructive on entry and on failure: a rejected file leaves this document
    // empty, not as it was. Callers that must survive a bad file load into a
    // fresh document and swap only on success (WorldDocument::Load, LoadZone).
    Scene.Clear();
    Retained_ = SceneSourceDocument{};
    CleanupGroups_ = {};

    std::string parseError;
    std::optional<SceneSourceDocument> parsed = ParseSceneSource(text, &parseError);
    if (!parsed.has_value())
    {
        Logging.GetLogger<EditorDocument>().Error("scene source: {}", parseError);
        if (error != nullptr)
            *error = std::move(parseError);
        Scene.SyncFromRegistry();
        return false;
    }

    const auto fail = [&](std::string message)
    {
        Logging.GetLogger<EditorDocument>().Error("scene source: {}", message);
        if (error != nullptr)
            *error = std::move(message);
        Scene.Clear();
        Scene.SyncFromRegistry();
        return false;
    };

    SceneSerializationContext context(Logging, Assets);
    for (const SceneSourceEntity& record : parsed->Entities)
    {
        const EntityId entity = Registry_.Components.CreateEntity();
        // Identity first: the component trait registers it in the index the
        // parent pass below resolves against.
        Registry_.Components.AddComponent(entity, PersistentIdComponent{ record.Id });

        for (const Json5Value::Member& member : record.Components.Members)
        {
            if (member.first == "persistent_id")
                continue; // the record id is authoritative
            if (IsRetiredComponent(member.first))
            {
                LoadRetiredComponent(member.first, entity, Registry_.Components);
                continue;
            }
            IComponentSerializer* serializer =
                EditorSceneSerializers().FindByJsonKey(member.first);
            if (serializer == nullptr)
                continue; // unknown component: retained, not lost
            serializer->RegisterStorage(Registry_);
            const JsonValue component = Json5ToJson(member.second);
            JsonReadArchive archive(component);
            if (!serializer->Load(archive, entity, Registry_, context))
                return fail("entity " + PersistentEntityIdToString(record.Id)
                    + ": component '" + member.first + "' failed to load");
        }

        Scene.TrackEntity(entity);
        Scene.SetEntityVisible(entity, !record.Hidden);
        Scene.SetEntityLocked(entity, record.Locked);
    }

    // Parents second, once every record's identity is resolvable. A parent id
    // naming an instance stays unwired here: the instance's entities are a
    // derived projection, not part of the source load.
    if (const auto* index = Registry_.Components.TryGetResource<PersistentEntityIndex>())
        for (const SceneSourceEntity& record : parsed->Entities)
        {
            if (!record.Parent.IsValid())
                continue;
            const EntityId child = index->TryResolve(record.Id);
            const EntityId parent = index->TryResolve(record.Parent);
            if (child.IsValid() && parent.IsValid())
                (void)Scene.SetParent(child, parent);
        }

    if (parsed->BrushMeshes.IsObject() && !parsed->BrushMeshes.Members.empty())
    {
        std::string sidecarProblems;
        BrushMeshStore& store = Scene.GetBrushMeshStore();
        DeserializeBrushMeshes(Json5ToJson(parsed->BrushMeshes), store, &sidecarProblems);
        std::vector<BrushId> loaded;
        for (const auto& [id, record] : store.All())
            loaded.push_back(BrushId{ id });
        for (const BrushId id : loaded)
            store.Set(id, CurrentMaterials(*store.FindRecord(id)));
        if (!sidecarProblems.empty())
            Logging.GetLogger<EditorDocument>().Warn(
                "brush sidecar: entries skipped:\n{}", sidecarProblems);
    }

    Presentation = {};
    if (const Json5Value* presentation = parsed->Settings.Find("presentation"))
        if (std::string invalid; !ReadDataType(Json5ToJson(*presentation), Presentation, invalid, nullptr, "$"))
            return fail("settings.presentation: " + invalid);

    std::string invalid;
    std::optional<CleanupGroups> groups = ReadCleanupGroupsSetting(parsed->Settings, invalid);
    if (!groups.has_value())
        return fail("settings.cleanup_groups: " + invalid);
    CleanupGroups_ = std::move(*groups);

    if (const Json5Value* material = parsed->Settings.Find("default_material"))
        if (std::optional<AssetRef> ref = AssetRefFromJson(Json5ToJson(*material)))
        {
            DefaultMaterial = Current(std::move(*ref));
            DefaultMaterial.Type = AssetType::Material;
        }

    ReportUnresolvedRefs(parsed->Entities, "load");

    // Identity is authored, so a file that does not already carry it is rejected
    // rather than repaired (the parse enforces this; the check is the backstop).
    if (std::string identityError; !Scene.ValidateIdentities(&identityError))
        return fail("scene identity is invalid: " + identityError);

    SettleSources(*parsed);
    Retained_ = std::move(*parsed);

    // Expand the instance records into derived entities. Not an authored
    // mutation: whatever it reports lands in the diagnostics, never in Dirty.
    Projection.Reset();
    Projection.Rebuild();

    // A cook or a script can read world placements before any frame draws.
    Scene.RefreshDerivedTransforms();

    ReportUndeclaredTags();

    // The document was replaced wholesale, so whatever divergence the previous
    // contents had from disk went with them. Written directly because OnEdited
    // is for authored mutations, never loads.
    Dirty = false;
    return true;
}

EntitySnapshot EditorDocument::CaptureEntity(EntityId entity) const
{
    EntitySnapshot snapshot;
    SceneSerializationContext context(Logging, Assets);

    // One object per present component, keyed by JsonKey(): the same per-entity
    // layout SaveSceneJson produces, so RestoreEntity round-trips it.
    JsonValue::Object components;
    for (const auto& serializer : EditorSceneSerializers().Entries())
    {
        if (!serializer->HasComponent(entity, Registry_))
            continue;

        JsonWriteArchive archive;
        if (!serializer->Save(archive, entity, Registry_.Components, context) || !archive.Ok())
            continue;

        JsonValue component = archive.TakeValue();
        if (!component.IsNull())
            components.emplace_back(std::string(serializer->JsonKey()), std::move(component));
    }
    snapshot.Components = JsonValue(std::move(components));

    // The brush record lives in the sidecar store, not the registry, so capture
    // it separately along with the id the brush component serialized. A baked
    // brush keeps its dormant source under BakedBrushComponent instead.
    BrushId brushId;
    if (const BrushComponent* brush = Scene.TryGetBrush(entity))
        brushId = brush->Id;
    else if (const BakedBrushComponent* baked = Scene.TryGetBakedBrush(entity))
        brushId = baked->Source;
    if (brushId.IsValid())
    {
        snapshot.MeshId = brushId;
        if (const BrushRecord* record = Scene.GetBrushMeshStore().FindRecord(brushId))
            snapshot.Brush = *record;
    }

    // Parent by persistent identity: the handle dies with the entities, the
    // identity survives the round trip through destruction and restore.
    if (const EntityId parent = Scene.GetParent(entity); parent.IsValid())
        if (const auto* parentId = Registry_.Components.TryGet<PersistentIdComponent>(parent))
            snapshot.ParentId = parentId->Id;

    snapshot.Hidden = !Scene.IsEntityVisible(entity);
    snapshot.Locked = Scene.IsEntityLocked(entity);
    return snapshot;
}

EntityId EditorDocument::RestoreEntity(const EntitySnapshot& snapshot, bool freshMesh)
{
    SceneSerializationContext context(Logging, Assets);
    EntityId entity = Registry_.Components.CreateEntity();

    if (snapshot.Components.IsObject())
    {
        for (const auto& [key, componentData] : snapshot.Components.AsObject())
        {
            IComponentSerializer* serializer = nullptr;
            for (const auto& entry : EditorSceneSerializers().Entries())
                if (entry->JsonKey() == key)
                {
                    serializer = entry.get();
                    break;
                }
            if (serializer == nullptr)
                continue;

            serializer->RegisterStorage(Registry_);
            JsonReadArchive archive(componentData);
            serializer->Load(archive, entity, Registry_, context);
        }
    }

    // Adoption settles identity, and it follows liveness: an undone delete or a
    // cross-zone move restores its snapshot id (nothing live holds it), a
    // duplicate or copy of a live source mints fresh, and a recipe snapshot with
    // no id at all gets one. The components are loaded first so the id the
    // snapshot carries is the one being judged.
    Scene.TrackEntity(entity);

    if (snapshot.Brush.has_value())
    {
        if (freshMesh)
        {
            // Source is still alive and owns snapshot.MeshId: give the copy its own
            // record and repoint whichever component carries it (brush, or the baked
            // dormant source), so the two entities are independent.
            const BrushId id = Scene.GetBrushMeshStore().Create(*snapshot.Brush);
            if (Scene.TryGetBrush(entity) != nullptr)
                Scene.SetComponent(entity, BrushComponent{ id });
            else if (Scene.TryGetBakedBrush(entity) != nullptr)
                Scene.SetComponent(entity, BakedBrushComponent{ id });
        }
        else if (Scene.GetBrushMeshStore().FindRecord(snapshot.MeshId) == nullptr)
        {
            // Re-seat at the original id (the delete-undo case; the id is free
            // because destroy released it). BrushMeshStore::NextId is monotonic
            // and never reuses a freed id, so this cannot collide with a Create.
            // When the id is still LIVE the restore is an instance of an alive
            // mesh: leave the store alone so the shared mesh keeps any edits
            // made since the snapshot.
            Scene.GetBrushMeshStore().Set(snapshot.MeshId, *snapshot.Brush);
        }
    }

    // The parent resolves through live identity, so restore order matters to a
    // subtree: a composite that destroyed leaf-up restores parent-first, and
    // each child finds its parent already re-registered here. A parent that no
    // longer exists leaves the entity unparented rather than failing the
    // restore.
    if (snapshot.ParentId.IsValid())
        if (const auto* index = Registry_.Components.TryGetResource<PersistentEntityIndex>())
        {
            const EntityId parent = index->TryResolve(snapshot.ParentId);
            if (parent.IsValid())
                (void)Scene.SetParent(entity, parent);
        }

    Scene.SetEntityVisible(entity, !snapshot.Hidden);
    Scene.SetEntityLocked(entity, snapshot.Locked);
    return entity;
}

void EditorDocument::OverwriteEntity(EntityId entity, const EntitySnapshot& snapshot)
{
    SceneSerializationContext context(Logging, Assets);
    for (const auto& serializer : EditorSceneSerializers().Entries())
    {
        const JsonValue* recorded =
            snapshot.Components.IsObject() ? snapshot.Components.Find(serializer->JsonKey()) : nullptr;
        if (recorded != nullptr)
        {
            serializer->RegisterStorage(Registry_);
            JsonReadArchive archive(*recorded);
            (void)serializer->Load(archive, entity, Registry_, context);
        }
        else if (serializer->HasComponent(entity, Registry_) && serializer->IsRemovable())
        {
            (void)serializer->Remove(entity, Registry_);
        }
    }

    if (snapshot.Brush)
        Scene.GetBrushMeshStore().Set(snapshot.MeshId, *snapshot.Brush);

    EntityId parent;
    if (snapshot.ParentId.IsValid())
        if (const auto* index = Registry_.Components.TryGetResource<PersistentEntityIndex>())
            parent = index->TryResolve(snapshot.ParentId);
    (void)Scene.SetParent(entity, parent);

    Scene.SetEntityVisible(entity, !snapshot.Hidden);
    Scene.SetEntityLocked(entity, snapshot.Locked);
}

EntityId EditorDocument::DuplicateEntity(EntityId source)
{
    return RestoreEntity(CaptureEntity(source), /*freshMesh*/ true);
}

JsonValue EditorDocument::CaptureComponent(EntityId entity,
                                          const IComponentSerializer& serializer) const
{
    SceneSerializationContext context(Logging, Assets);
    JsonWriteArchive archive;
    if (!serializer.Save(archive, entity, Registry_.Components, context) || !archive.Ok())
        return {};
    return archive.TakeValue();
}

bool EditorDocument::RestoreComponent(EntityId entity,
                                     IComponentSerializer& serializer,
                                     const JsonValue& snapshot)
{
    if (!Registry_.Components.IsAlive(entity))
        return false;
    SceneSerializationContext context(Logging, Assets);
    serializer.RegisterStorage(Registry_);
    JsonReadArchive archive(snapshot);
    return serializer.Load(archive, entity, Registry_, context);
}

bool EditorDocument::Save()
{
    if (FilePath.empty())
        return false;

    Projection.Harvest();
    const SceneSourceDocument source = BuildSceneSource();
    ReportUnresolvedRefs(source.Entities, "save");
    const std::string text = WriteSceneSource(source);

    std::ofstream file(FilePath, std::ios::binary | std::ios::trunc);
    if (!file.is_open())
        return false;

    file << text;
    if (!file.good())
        return false;
    file.close();
    Baseline.Record(FilePath);

    Dirty = false;
    return true;
}

bool EditorDocument::SaveAs(std::string_view path)
{
    if (path.empty())
        return false;

    FilePath.assign(path);
    return Save();
}

bool EditorDocument::Load(std::string_view path, std::string* error)
{
    std::ifstream file{ std::string(path), std::ios::binary };
    if (!file.is_open())
    {
        if (error != nullptr)
            *error = "the file could not be opened";
        return false;
    }

    std::ostringstream buffer;
    buffer << file.rdbuf();

    if (!LoadFromSceneText(buffer.str(), error))
        return false;

    FilePath.assign(path);
    Baseline.Record(FilePath);
    return true;
}

void EditorDocument::New()
{
    Scene.Clear();
    Retained_ = SceneSourceDocument{};
    CleanupGroups_ = {};
    Projection.Reset();
    FilePath.clear();
    Baseline.RecordAbsent();
    Dirty = false;
}

bool EditorDocument::HasFilePath() const
{
    return !FilePath.empty();
}

bool EditorDocument::IsExternallyModified() const
{
    return !FilePath.empty() && Baseline.FileChanged(FilePath);
}

void EditorDocument::MarkDirty(bool dirty)
{
    Dirty = dirty;
    if (dirty)
        ++Revision_;
    if (dirty && OnEdited)
        OnEdited();
}

EditorScene& EditorDocument::GetScene()
{
    return Scene;
}

const EditorScene& EditorDocument::GetScene() const
{
    return Scene;
}

const Registry& EditorDocument::GetRegistry() const
{
    return Registry_;
}

const AssetRef& EditorDocument::GetDefaultMaterial() const
{
    return DefaultMaterial;
}

void EditorDocument::SetDefaultMaterial(AssetRef material)
{
    DefaultMaterial = std::move(material);
}

const PresentationSettingsLayer& EditorDocument::GetPresentation() const
{
    return Presentation;
}

void EditorDocument::SetPresentation(PresentationSettingsLayer presentation)
{
    Presentation = std::move(presentation);
}
