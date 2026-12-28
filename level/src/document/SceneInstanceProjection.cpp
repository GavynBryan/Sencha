#include "SceneInstanceProjection.h"

#include "EditorScene.h"
#include "scene_source/SceneSourcePaths.h"

#include "DocumentSerialization.h"
#include "EntityNameComponent.h"
#include "brush/BrushMeshSerialization.h"
#include "brush/BrushModifierSerialization.h"
#include "scene_source/Json5Composition.h"
#include "scene_source/Json5Convert.h"

#include <core/composition/CompositionPatch.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/IComponentSerializer.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <utility>

namespace
{
    Json5Value WithoutDocumentLocal(const Json5Value& components)
    {
        Json5Value kept = components;
        std::erase_if(kept.Members, [](const Json5Value::Member& member) { return IsDocumentLocalComponent(member.first); });
        return kept;
    }

    // Strips the document-local components from a record destined for a
    // placement: brush geometry cannot cross documents by id.
    void StripDocumentLocal(Json5Value& components, Logger& log,
                            PersistentEntityId id)
    {
        const std::size_t before = components.Members.size();
        std::erase_if(components.Members, [](const Json5Value::Member& member)
                      { return IsDocumentLocalComponent(member.first); });
        if (components.Members.size() != before)
            log.Warn("scene projection: entity {} carries brush geometry the "
                     "placement record cannot hold; it stays editor-local",
                     PersistentEntityIdToString(id));
    }

    // The cleanup group id a brush_cook among `components` names; none when
    // it names no group.
    std::optional<std::uint32_t> NamedCleanupGroup(const Json5Value& components)
    {
        const Json5Value* cook = components.Find("brush_cook");
        const Json5Value* cleanup = cook != nullptr ? cook->Find("cleanup") : nullptr;
        const Json5Value* group = cook != nullptr ? cook->Find("group") : nullptr;
        if (cleanup == nullptr || !cleanup->IsString() || cleanup->Text != "group" || group == nullptr
            || !group->IsNumber())
            return std::nullopt;
        return static_cast<std::uint32_t>(group->Number);
    }

    void RenameCleanupGroup(Json5Value& brushCook, CleanupGroupId id)
    {
        if (Json5Value* group = brushCook.FindMutable("group"); group != nullptr && group->IsNumber())
            group->Number = static_cast<double>(id.Value);
    }

    bool StatesCleanupGroup(const Json5Value& overrides)
    {
        const Json5Value* cook = overrides.Find("brush_cook");
        return cook != nullptr && cook->Find("group") != nullptr;
    }

    // One with nothing said about where it goes is let in: that is said next.
    bool RefusesAnInclude(const CompositionDiagnostic& diagnostic)
    {
        return diagnostic.Code == "include_conflict"
            || (diagnostic.Path.starts_with("$.includes[") && diagnostic.Code != "fragment_target_unstated");
    }

    [[nodiscard]] SceneElementPath InnerPath(const SceneElementPath& outer)
    {
        SceneElementPath inner;
        inner.Elements.assign(outer.Elements.begin() + 1, outer.Elements.end());
        return inner;
    }
} // namespace

SceneInstanceProjection::SceneInstanceProjection(Registry& registry,
                                                 EditorScene& scene,
                                                 SceneSourceDocument& records,
                                                 LoggingProvider& logging)
    : Registry_(registry)
    , Scene(scene)
    , Records(records)
    , Logging(logging)
    , Rules(registry.Components)
{
}

std::optional<Json5Value> SceneInstanceProjection::PatchFromBaseline(const Json5Value& baseline,
                                                                    const Json5Value& live) const
{
    return PatchFrom(WithoutDocumentLocal(baseline), WithoutDocumentLocal(live), &Rules.EntitySchema());
}

const CleanupGroup* SceneInstanceProjection::FindImportedCleanupGroup(CleanupGroupId id) const
{
    const auto found = std::ranges::find(ImportedGroups, id, [](const ImportedGroup& group) { return group.Group.Id; });
    return found != ImportedGroups.end() ? &found->Group : nullptr;
}

std::optional<CleanupGroupId> SceneInstanceProjection::ImportedGroupOf(const ResolvedSceneEntity& element)
{
    const std::optional<std::uint32_t> named = NamedCleanupGroup(element.SourceComponents);
    if (!named.has_value() || element.SourceSettings == nullptr)
        return std::nullopt;
    const CleanupGroupId sourceId{ *named };
    const auto seen = std::ranges::find_if(ImportedGroups, [&](const ImportedGroup& group) {
        return group.Settings == element.SourceSettings && group.SourceId == sourceId;
    });
    if (seen != ImportedGroups.end())
        return seen->Group.Id;

    std::string error;
    const std::optional<CleanupGroups> listed = ReadCleanupGroupsSetting(*element.SourceSettings, error);
    const CleanupGroup* source = listed.has_value() ? listed->Find(sourceId) : nullptr;
    if (source == nullptr)
        return CleanupGroupId{};
    CleanupGroup group = *source;
    group.Id = CleanupGroupId{ kImportedCleanupGroupBase + static_cast<std::uint32_t>(ImportedGroups.size()) };
    ImportedGroups.push_back({ element.SourceSettings, sourceId, std::move(group) });
    return ImportedGroups.back().Group.Id;
}

void SceneInstanceProjection::Reset()
{
    ImportedGroups.clear();
    Elements.clear();
    AddedBrushes.clear();
    Diagnostics_ = SceneProjectionDiagnostics{};
    Waiting.clear();
    const auto* index = Registry_.Components.TryGetResource<PersistentEntityIndex>();
    if (index == nullptr)
        return;
    for (const SceneSourceEntity& entity : Records.Entities)
        if (const EntityId child = index->TryResolve(entity.Id);
            child.IsValid() && entity.Parent.IsValid() && !Scene.GetParent(child).IsValid())
            Wait({ entity.Id, entity.Parent, LocalOf(child) });
}

void SceneInstanceProjection::KeepBrush(EntityId entity)
{
    const BrushComponent* brush = Scene.TryGetBrush(entity);
    const BakedBrushComponent* baked = Scene.TryGetBakedBrush(entity);
    const BrushId id = brush != nullptr ? brush->Id : baked != nullptr ? baked->Source : BrushId{};
    if (const BrushRecord* record = Scene.GetBrushMeshStore().FindRecord(id))
        AddedBrushes.insert_or_assign(Scene.PersistentIdOf(entity).Value, AddedBrush{ id, *record, baked != nullptr });
}

void SceneInstanceProjection::RestoreBrush(EntityId entity, PersistentEntityId id)
{
    const auto kept = AddedBrushes.extract(id.Value);
    if (kept.empty())
        return;
    const AddedBrush& brush = kept.mapped();
    // Another entity that shares it may have changed it since.
    if (Scene.GetBrushMeshStore().FindRecord(brush.Id) == nullptr)
        Scene.GetBrushMeshStore().Set(brush.Id, brush.Record);
    if (brush.Baked)
        Registry_.Components.AddComponent(entity, BakedBrushComponent{ brush.Id });
    else
        Registry_.Components.AddComponent(entity, BrushComponent{ brush.Id });
}

void SceneInstanceProjection::Forget(SceneInstanceId instance)
{
    // Undoing the break makes the placement again from its record.
    for (const auto& [pid, element] : Elements)
        if (element.Added && element.Instance == instance)
            KeepBrush(Scene.EntityWithPersistentId(PersistentEntityId{ pid }));
    std::erase_if(Elements, [&](const auto& entry)
                  { return entry.second.Path.Elements.front() == instance.Value; });
}

void SceneInstanceProjection::SetContentRoots(std::vector<std::filesystem::path> roots)
{
    Roots = std::move(roots);
    Sources_.reset();
}

SceneSourceCache& SceneInstanceProjection::Sources()
{
    if (Sources_ == nullptr)
        Sources_ = std::make_unique<SceneSourceCache>(Roots);
    return *Sources_;
}

void SceneInstanceProjection::Rebuild()
{
    Expand();

    // Every path through the expansion invalidated the previous projection's
    // handles, including the ones that expanded nothing, so the announcement
    // is unconditional.
    if (Observer)
        Observer();
}

// The source's values in the shape a live entity serializes to.
//
// An override is "how this entity differs from what its source says", so that
// is what the harvest has to diff against. Reading the baseline back off the
// instantiated entity would measure against the post-override values instead,
// and an override the load had already applied would look like no override at
// all -- which silently dropped it from the record on the next save.
//
// The values are materialized on a scratch entity and read back through the
// serializers, so both sides of the diff are serializer output rather than one
// side being file text. The scratch is never tracked and never identified, so
// it takes no part in the document beyond the moment it exists. Document-local
// components (brush geometry, which names sidecar ids) never enter a diff, so
// they are skipped.
Json5Value SceneInstanceProjection::SerializeSourceBaseline(
    const Json5Value& components, SceneSerializationContext& context)
{
    const EntityId scratch = Registry_.Components.CreateEntity();
    for (const Json5Value::Member& member : components.Members)
    {
        if (IsDocumentLocalComponent(member.first))
            continue;
        if (IsRetiredComponent(member.first))
        {
            LoadRetiredComponent(member.first, scratch, Registry_.Components);
            continue;
        }
        IComponentSerializer* serializer =
            EditorSceneSerializers().FindByJsonKey(member.first);
        if (serializer == nullptr)
            continue;
        serializer->RegisterStorage(Registry_);
        const JsonValue value = Json5ToJson(member.second);
        JsonReadArchive archive(value);
        (void)serializer->Load(archive, scratch, Registry_, context);
    }
    Json5Value baseline = SerializeEntityComponents(scratch, Registry_, context);
    Registry_.Components.DestroyEntity(scratch);
    return baseline;
}

const SceneInstanceProjection::ProjectedElement* SceneInstanceProjection::ElementOf(EntityId entity) const
{
    const auto* id = Registry_.Components.TryGet<PersistentIdComponent>(entity);
    const auto found = id != nullptr ? Elements.find(id->Id.Value) : Elements.end();
    return found != Elements.end() ? &found->second : nullptr;
}

const SceneInstanceProjection::ProjectedElement* SceneInstanceProjection::SourceElementOf(EntityId entity) const
{
    const ProjectedElement* element = ElementOf(entity);
    return element != nullptr && !element->Added ? element : nullptr;
}

const SceneInstanceProjection::ProjectedElement* SceneInstanceProjection::SourceElementAbove(EntityId entity) const
{
    EntityId parent = Scene.GetParent(entity);
    while (parent.IsValid() && SourceElementOf(parent) == nullptr)
        parent = Scene.GetParent(parent);
    return SourceElementOf(parent);
}

Transform3f SceneInstanceProjection::LocalOf(EntityId entity) const
{
    const Transform3f* local = entity.IsValid() ? Scene.TryGetLocalTransform(entity) : nullptr;
    return local != nullptr ? *local : Transform3f::Identity();
}

Transform3f SceneInstanceProjection::PlaceUnderSource(EntityId entity) const
{
    Transform3f place = LocalOf(entity);
    for (EntityId parent = Scene.GetParent(entity); parent.IsValid() && SourceElementOf(parent) == nullptr;
         parent = Scene.GetParent(parent))
        place = LocalOf(parent) * place;
    return place;
}

std::vector<SceneInstanceProjection::WaitingEntity> SceneInstanceProjection::EntitiesUnderInherited() const
{
    std::vector<WaitingEntity> beneath;
    for (const EntityId entity : Scene.GetAllEntities())
    {
        const PersistentEntityId id = Scene.PersistentIdOf(entity);
        const EntityId parent = Scene.GetParent(entity);
        if (id.IsValid() && !Elements.contains(id.Value) && IsInherited(parent))
            beneath.push_back({ .Child = id, .Parent = Scene.PersistentIdOf(parent), .Local = LocalOf(entity) });
    }
    return beneath;
}

void SceneInstanceProjection::Wait(WaitingEntity entity)
{
    const auto waiting = std::ranges::find(Waiting, entity.Child, &WaitingEntity::Child);
    if (waiting != Waiting.end())
        *waiting = entity;
    else
        Waiting.push_back(entity);
}

const SceneInstanceProjection::WaitingEntity* SceneInstanceProjection::WaitingEntryOf(EntityId entity) const
{
    if (Scene.GetParent(entity).IsValid())
        return nullptr;
    const auto found = std::ranges::find(Waiting, Scene.PersistentIdOf(entity), &WaitingEntity::Child);
    return found != Waiting.end() && LocalOf(entity) == found->Local ? &*found : nullptr;
}

PersistentEntityId SceneInstanceProjection::ParentIdOf(EntityId entity) const
{
    if (const EntityId parent = Scene.GetParent(entity); parent.IsValid())
        return Scene.PersistentIdOf(parent);
    const WaitingEntity* waiting = WaitingEntryOf(entity);
    return waiting != nullptr ? waiting->Parent : PersistentEntityId{};
}

SceneSourceDocument SceneInstanceProjection::ToCompose() const
{
    SceneSourceDocument composed;
    static_cast<SceneEnvelope&>(composed) = Records;
    composed.InheritedPatches = Records.InheritedPatches;
    composed.Instances = Records.Instances;
    for (const EntityId entity : Scene.GetAllEntities())
        if (const PersistentEntityId id = Scene.PersistentIdOf(entity);
            id.IsValid() && !Elements.contains(id.Value))
        {
            SceneSourceEntity& own = composed.Entities.emplace_back();
            own.Id = id;
            own.Parent = ParentIdOf(entity);
        }
    return composed;
}

std::optional<SceneCompositionResult> SceneInstanceProjection::ResolveWith(const SceneEnvelope& envelope,
                                                                          std::string& error)
{
    SceneSourceDocument composed = ToCompose();
    static_cast<SceneEnvelope&>(composed) = envelope;
    composed.Instances.clear();
    SceneSourceCache& sources = Sources();
    std::optional<SceneCompositionResult> resolved = ResolveSceneComposition(composed, sources, &error, &Rules);
    if (!resolved.has_value() && !sources.LastError().empty())
        error += " (" + sources.LastError() + ")";
    return resolved;
}

bool SceneInstanceProjection::CanBuildFrom(const SceneEnvelope& candidate, std::string_view ownPath, std::string& error)
{
    Harvest();
    const std::optional<SceneCompositionResult> resolved = ResolveWith(candidate, error);
    if (!resolved.has_value())
        return false;
    if (!ownPath.empty() && std::ranges::find(resolved->Sources, ownPath) != resolved->Sources.end())
    {
        error = "it is itself built from this scene";
        return false;
    }
    std::string ignored;
    const std::optional<SceneCompositionResult> now = ResolveWith(Records, ignored);
    const auto added = std::ranges::find_if(resolved->Diagnostics, [&](const CompositionDiagnostic& diagnostic) {
        return RefusesAnInclude(diagnostic)
            && (!now.has_value() || std::ranges::find(now->Diagnostics, diagnostic) == now->Diagnostics.end());
    });
    if (added == resolved->Diagnostics.end())
        return true;
    error = added->Message;
    return false;
}

// Leaf-up over everything the previous projection created.
void SceneInstanceProjection::DestroyProjected()
{
    // A projected one's parent is in its record, which its next expansion reads.
    std::erase_if(Waiting, [&](const WaitingEntity& waiting) { return Elements.contains(waiting.Child.Value); });
    const std::vector<WaitingEntity> dropped = EntitiesUnderInherited();
    std::vector<EntityId> doomed;
    if (const auto* index =
            Registry_.Components.TryGetResource<PersistentEntityIndex>())
    {
        for (const auto& [pid, element] : Elements)
        {
            const EntityId entity = index->TryResolve(PersistentEntityId{ pid });
            if (!entity.IsValid())
                continue;
            doomed.push_back(entity);
            if (element.Added)
                KeepBrush(entity);
        }
    }
    // Depth computed once per entity: the comparator runs O(n log n)
    // times and a chain walk per call turns the sort quadratic.
    std::vector<std::pair<std::size_t, EntityId>> byDepth;
    byDepth.reserve(doomed.size());
    for (EntityId entity : doomed)
    {
        std::size_t depth = 0;
        for (EntityId parent = Scene.GetParent(entity);
             parent.IsValid() && depth < doomed.size() + 1;
             parent = Scene.GetParent(parent))
            ++depth;
        byDepth.emplace_back(depth, entity);
    }
    std::sort(byDepth.begin(), byDepth.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [depth, entity] : byDepth)
        if (Scene.HasEntity(entity))
            Scene.DestroyEntity(entity);
    if (const auto* index = Registry_.Components.TryGetResource<PersistentEntityIndex>())
        for (const WaitingEntity& entity : dropped)
        {
            if (auto* local = Registry_.Components.TryGet<LocalTransform>(index->TryResolve(entity.Child)))
                local->Value = entity.Local;
            Wait(entity);
        }
}

void SceneInstanceProjection::ParentProjected(std::span<const ResolvedSceneEntity> elements)
{
    for (const ResolvedSceneEntity& element : elements)
    {
        const auto projected = Elements.find(element.Id.Value);
        if (projected == Elements.end() || !element.Parent.IsValid())
            continue;
        const EntityId child = Scene.EntityWithPersistentId(element.Id);
        const EntityId parent = Scene.EntityWithPersistentId(element.Parent);
        if (child.IsValid() && parent.IsValid())
            (void)Scene.SetParent(child, parent);
        else if (child.IsValid() && projected->second.Root)
            Wait({ .Child = element.Id, .Parent = element.Parent, .Local = LocalOf(child) });
    }
}

void SceneInstanceProjection::RehangEntities()
{
    std::erase_if(Waiting, [&](const WaitingEntity& waiting) {
        const EntityId child = Scene.EntityWithPersistentId(waiting.Child);
        if (!child.IsValid() || WaitingEntryOf(child) == nullptr)
            return true;
        const EntityId parent = Scene.EntityWithPersistentId(waiting.Parent);
        return parent.IsValid() && Scene.SetParent(child, parent);
    });
}

// Brush geometry names a mesh in the sidecar of the document that defines it, so that mesh comes along under a fresh id.
void SceneInstanceProjection::CopyBrush(EntityId entity, std::string_view component, const Json5Value& value,
                                        const Json5Value* sidecar)
{
    const Json5Value* id = value.Find("id");
    const Json5Value* which = id != nullptr ? id : value.Find("source");
    if (sidecar == nullptr || !sidecar->IsObject() || which == nullptr || !which->IsNumber())
        return;
    const std::string meshKey = std::to_string(static_cast<std::uint32_t>(which->Number));
    const Json5Value* mesh = sidecar->Find(meshKey);
    if (mesh == nullptr)
    {
        Logging.GetLogger<SceneInstanceProjection>().Warn(
            "scene projection: instance brush mesh '{}' missing from its source sidecar", meshKey);
        return;
    }
    const BrushId copied = Scene.GetBrushMeshStore().Create(BrushRecordFromJson(Json5ToJson(*mesh)));
    if (component == "brush")
        Registry_.Components.AddComponent(entity, BrushComponent{ copied });
    else
        Registry_.Components.AddComponent(entity, BakedBrushComponent{ copied });
}

void SceneInstanceProjection::Instantiate(const ResolvedSceneEntity& element, std::optional<CleanupGroupId> imported,
                                          SceneSerializationContext& context)
{
    Logger& log = Logging.GetLogger<SceneInstanceProjection>();
    const EntityId entity = Registry_.Components.CreateEntity();
    Registry_.Components.AddComponent(entity,
                                      PersistentIdComponent{ element.Id });

    for (const Json5Value::Member& member : element.Components.Members)
    {
        if (member.first == "persistent_id")
            continue;

        if (IsDocumentLocalComponent(member.first))
        {
            CopyBrush(entity, member.first, member.second, element.SourceBrushMeshes);
            continue;
        }

        if (IsRetiredComponent(member.first))
        {
            LoadRetiredComponent(member.first, entity, Registry_.Components);
            continue;
        }
        IComponentSerializer* serializer =
            EditorSceneSerializers().FindByJsonKey(member.first);
        if (serializer == nullptr)
            continue; // unknown to this build; the record still holds it
        serializer->RegisterStorage(Registry_);
        // A group the source named stays the source's until an override
        // names another, which is already in this document's ids.
        Json5Value renumbered;
        const Json5Value* brushCook = &member.second;
        if (imported.has_value() && member.first == "brush_cook" && !StatesCleanupGroup(element.Overrides))
        {
            renumbered = member.second;
            RenameCleanupGroup(renumbered, *imported);
            brushCook = &renumbered;
        }
        const JsonValue value = Json5ToJson(*brushCook);
        JsonReadArchive archive(value);
        if (!serializer->Load(archive, entity, Registry_, context))
            log.Warn("scene projection: component '{}' on '{}' failed to load",
                     member.first, element.Path.ToString());
    }

    if (element.IsAdded)
        RestoreBrush(entity, element.Id);

    Scene.TrackEntity(entity);
    Scene.SetEntityVisible(entity, !element.Hidden);
    Scene.SetEntityLocked(entity, element.Locked);
}

void SceneInstanceProjection::Expand()
{
    // The records must already say everything the live projection knows,
    // because the projection is about to be destroyed.
    Harvest();

    DestroyProjected();
    Elements.clear();
    ImportedGroups.clear();
    Diagnostics_ = SceneProjectionDiagnostics{};
    ComposedFrom_.clear();

    if (Records.Instances.empty() && Records.Extends.empty() && Records.Includes.empty())
        return;

    SceneSourceCache& sources = Sources();
    std::string resolveError;
    const SceneSourceDocument composed = ToCompose();
    const std::optional<SceneCompositionResult> resolved =
        ResolveSceneComposition(composed, sources, &resolveError, &Rules, { .Provenance = !Records.Extends.empty() });
    if (!resolved.has_value())
    {
        if (!sources.LastError().empty())
            resolveError += " (" + sources.LastError() + ")";
        Diagnostics_.ResolveError = resolveError;
        Logging.GetLogger<SceneInstanceProjection>().Error(
            "scene projection: {}", resolveError);
        return;
    }

    for (const auto& [instance, path] : resolved->MissingIds)
        Diagnostics_.MissingIds.push_back(
            PersistentEntityIdToString(PersistentEntityId{ instance.Value })
            + ": " + path.ToString());
    Diagnostics_.DanglingOverrides = resolved->DanglingOverrides;
    ComposedFrom_ = resolved->Sources;
    for (const CompositionDiagnostic& diagnostic : resolved->Diagnostics)
        Diagnostics_.Composition.push_back(diagnostic.Code + " " + diagnostic.Path + ": " + diagnostic.Message);

    // Instantiate the expanded entities -- everything the resolver produced
    // beyond the document's own locals, which are already live.
    SceneSerializationContext context(Logging, Assets);
    for (const ResolvedSceneEntity& element : resolved->Entities)
    {
        if (!element.Instance.IsValid() && !element.IsInherited)
            continue; // a local: already live

        const std::optional<CleanupGroupId> imported = ImportedGroupOf(element);
        Instantiate(element, imported, context);

        ProjectedElement record;
        record.Path = element.Path;
        record.Instance = element.Instance;
        record.Root = element.IsInstanceRoot;
        record.Added = element.IsAdded;
        record.Inherited = element.IsInherited;
        Json5Value sourceComponents = element.SourceComponents;
        if (imported.has_value())
            RenameCleanupGroup(*sourceComponents.FindMutable("brush_cook"), *imported);
        record.Baseline = SerializeSourceBaseline(sourceComponents, context);
        record.BaselineProvenance = element.SourceProvenance;
        Elements.emplace(element.Id.Value, std::move(record));
    }

    // Parentage second, everything now resolvable.
    ParentProjected(resolved->Entities);
    RehangEntities();
}

bool SceneInstanceProjection::MintMissingIds()
{
    std::string resolveError;
    const std::optional<SceneCompositionResult> resolved =
        ResolveSceneComposition(ToCompose(), Sources(), &resolveError);
    if (!resolved.has_value() || resolved->MissingIds.empty())
        return false;

    for (const auto& [instanceId, path] : resolved->MissingIds)
    {
        for (SceneInstanceRecord& record : Records.Instances)
        {
            if (record.Id != instanceId)
                continue;
            const bool recorded = std::any_of(
                record.EntityIds.begin(), record.EntityIds.end(),
                [&](const auto& entry) { return entry.first == path; });
            if (!recorded)
                record.EntityIds.emplace_back(path, Scene.MintPersistentId());
            break;
        }
    }

    Rebuild();
    return true;
}

const Json5Value* SceneInstanceProjection::BaselineOf(EntityId entity) const
{
    const ProjectedElement* element = ElementOf(entity);
    return element != nullptr && !element->Root && !element->Added ? &element->Baseline : nullptr;
}

const CompositionProvenance* SceneInstanceProjection::InheritedProvenanceOf(EntityId entity) const
{
    const ProjectedElement* element = ElementOf(entity);
    return element != nullptr && element->Inherited ? &element->BaselineProvenance : nullptr;
}

bool SceneInstanceProjection::ReadBaselineComponent(EntityId entity, IComponentSerializer& serializer,
                                                    const std::function<void(std::span<const std::byte>)>& read)
{
    const Json5Value* baseline = BaselineOf(entity);
    if (baseline == nullptr)
        return false;
    const Json5Value* component = baseline->Find(serializer.JsonKey());
    if (component == nullptr)
        return false;

    // Materialize on a scratch entity so the bytes come out of the same
    // serializer path the live entity's went in through; never tracked, so
    // it takes no part in the document beyond this call.
    SceneSerializationContext context(Logging, Assets);
    const EntityId scratch = Registry_.Components.CreateEntity();
    serializer.RegisterStorage(Registry_);
    const JsonValue value = Json5ToJson(*component);
    JsonReadArchive archive(value);
    const bool loaded = serializer.Load(archive, scratch, Registry_, context);
    if (loaded)
    {
        const ComponentId id =
            Registry_.Components.GetComponentIdByType(serializer.TypeId());
        const ComponentMeta* meta = Registry_.Components.GetMeta(id);
        if (const void* raw = Registry_.Components.GetComponentRaw(scratch, id);
            raw != nullptr && meta != nullptr && meta->Size > 0)
            read({ static_cast<const std::byte*>(raw), meta->Size });
    }
    Registry_.Components.DestroyEntity(scratch);
    return loaded;
}

bool SceneInstanceProjection::DependsOnSource(std::string_view assetPath) const
{
    for (const SceneInstanceRecord& record : Records.Instances)
        if (record.Source == assetPath)
            return true;
    return Sources_ != nullptr && Sources_->HasRequested(assetPath);
}

bool SceneInstanceProjection::ReloadSources(std::span<const std::string> assetPaths)
{
    bool any = false;
    for (const std::string& assetPath : assetPaths)
    {
        if (!DependsOnSource(assetPath))
            continue;
        if (Sources_ != nullptr)
            Sources_->Invalidate(assetPath);
        any = true;
    }
    if (any)
        Rebuild();
    return any;
}

void SceneInstanceProjection::Harvest()
{
    if (Elements.empty())
    {
        // Made again by a redo while its placement could not be: it is the document's own.
        for (SceneInstanceRecord& record : Records.Instances)
            std::erase_if(record.AddedEntities, [&](const SceneAddedEntity& added) {
                return Scene.EntityWithPersistentId(added.Id).IsValid();
            });
        return;
    }

    const auto* index = Registry_.Components.TryGetResource<PersistentEntityIndex>();
    if (index == nullptr)
        return;

    HarvestInherited(*index);

    std::unordered_map<std::uint64_t, RecordHarvest> byInstance;
    for (const SceneInstanceRecord& record : Records.Instances)
        byInstance.emplace(record.Id.Value, RecordHarvest{});

    HarvestProjectedElements(*index, byInstance);
    const std::vector<std::uint64_t> takenOut = HarvestAddedEntities(byInstance);
    FoldHarvestsIntoRecords(*index, byInstance);
    for (const std::uint64_t id : takenOut)
        Elements.erase(id);
}

void SceneInstanceProjection::HarvestInherited(const PersistentEntityIndex& index)
{
    SceneSerializationContext context(Logging, Assets);
    std::vector<std::pair<PersistentEntityId, Json5Value>> patches;
    std::vector<std::uint64_t> harvested;
    for (const auto& [pid, element] : Elements)
    {
        if (!element.Inherited)
            continue;
        const EntityId entity = index.TryResolve(PersistentEntityId{ pid });
        if (!entity.IsValid() || !Scene.HasEntity(entity))
            continue;
        harvested.push_back(pid);
        if (std::optional<Json5Value> patch =
                PatchFromBaseline(element.Baseline, SerializeEntityComponents(entity, Registry_, context)))
            patches.emplace_back(PersistentEntityId{ pid }, std::move(*patch));
    }
    const auto harvestedId = [&](PersistentEntityId id) {
        return std::ranges::find(harvested, id.Value) != harvested.end();
    };
    for (auto& entry : Records.InheritedPatches)
        if (!harvestedId(entry.first))
            patches.push_back(std::move(entry));
    const auto byId = [](const auto& a, const auto& b) { return a.first.Value < b.first.Value; };
    std::ranges::sort(patches, byId);
    Records.InheritedPatches = std::move(patches);
}

// Phase one: every element the projection produced lands in its instance's
// harvest bucket -- the root's liveness, a member's sparse diff against its
// baseline, or a suppression.
void SceneInstanceProjection::HarvestProjectedElements(
    const PersistentEntityIndex& index,
    std::unordered_map<std::uint64_t, RecordHarvest>& byInstance)
{
    SceneSerializationContext context(Logging, Assets);
    std::vector<std::pair<const std::uint64_t, ProjectedElement>*> ordered;
    ordered.reserve(Elements.size());
    for (auto& entry : Elements)
        ordered.push_back(&entry);
    std::sort(ordered.begin(), ordered.end(),
              [](const auto* a, const auto* b)
              { return a->second.Path.Elements < b->second.Path.Elements; });

    for (const auto* entry : ordered)
    {
        const std::uint64_t pid = entry->first;
        const ProjectedElement& element = entry->second;
        if (element.Inherited || element.Added)
            continue;
        const std::uint64_t owner = element.Path.Elements.front();
        const auto harvest = byInstance.find(owner);
        if (harvest == byInstance.end())
            continue;

        const EntityId entity = index.TryResolve(PersistentEntityId{ pid });
        const bool alive = entity.IsValid() && Scene.HasEntity(entity);

        if (element.Root)
        {
            harvest->second.RootSeen = true;
            harvest->second.RootAlive = alive;
            continue;
        }

        if (!alive)
        {
            harvest->second.Suppressed.push_back(InnerPath(element.Path));
            continue;
        }

        const Json5Value live = SerializeEntityComponents(entity, Registry_, context);
        if (std::optional<Json5Value> patch = PatchFromBaseline(element.Baseline, live))
            harvest->second.Patches.emplace_back(InnerPath(element.Path), std::move(*patch));
    }
}

void SceneInstanceProjection::PlaceDirectlyUnderSource(Json5Value& components, EntityId entity,
                                                       SceneSerializationContext& context)
{
    const EntityId scratch = Registry_.Components.CreateEntity();
    Registry_.Components.AddComponent(scratch, LocalTransform{ PlaceUnderSource(entity) });
    for (Json5Value::Member& placed : SerializeEntityComponents(scratch, Registry_, context).Members)
        if (Json5Value* stated = components.FindMutable(placed.first))
            *stated = std::move(placed.second);
    Registry_.Components.DestroyEntity(scratch);
}

// Phase two: entities authored beneath a placement belong to it as added
// entities, not to the document's local list -- a local record cannot legally
// name a projected parent. The whole live state is the record. Deeper authored
// trees flatten: a record can only name an entity the source has as its parent.
std::vector<std::uint64_t> SceneInstanceProjection::HarvestAddedEntities(
    std::unordered_map<std::uint64_t, RecordHarvest>& byInstance)
{
    std::vector<std::uint64_t> takenOut;
    SceneSerializationContext context(Logging, Assets);
    Logger& log = Logging.GetLogger<SceneInstanceProjection>();
    for (const EntityId entity : Scene.GetAllEntities())
    {
        const PersistentEntityId id = Scene.PersistentIdOf(entity);
        if (!id.IsValid() || SourceElementOf(entity) != nullptr)
            continue;
        const ProjectedElement* above = SourceElementAbove(entity);
        if (above == nullptr || above->Inherited)
        {
            takenOut.push_back(id.Value);
            continue;
        }
        const auto harvest = byInstance.find(above->Path.Elements.front());
        if (harvest == byInstance.end())
            continue; // the placement is going, and takes it along

        SceneAddedEntity record;
        record.Id = id;
        record.ParentPath = above->Root ? SceneElementPath{} : InnerPath(above->Path);
        record.Components = SerializeEntityComponents(entity, Registry_, context);
        if (SourceElementOf(Scene.GetParent(entity)) == nullptr)
            PlaceDirectlyUnderSource(record.Components, entity, context);
        StripDocumentLocal(record.Components, log, id);
        harvest->second.AddedEntities.push_back(std::move(record));
        ProjectedElement& added = Elements[id.Value];
        added.Path.Elements = { harvest->first, id.Value };
        added.Instance = SceneInstanceId{ harvest->first };
        added.Added = true;
    }
    for (auto& [instance, harvest] : byInstance)
        std::ranges::sort(harvest.AddedEntities, {}, [](const SceneAddedEntity& added) { return added.Id.Value; });
    return takenOut;
}

// Phase three: fold each harvest into its record. A record the projection
// never produced a root for is not the harvest's to judge; a dead projected
// root means the placement was deleted. Entries whose paths this projection
// did not produce -- dangling, possibly meaningful to a build that resolves
// more -- carry over rather than evaporating.
void SceneInstanceProjection::FoldHarvestsIntoRecords(
    const PersistentEntityIndex& index,
    std::unordered_map<std::uint64_t, RecordHarvest>& byInstance)
{
    // Each record probes this once per stored override, so the projection is
    // indexed up front instead of rescanned (and re-allocated) per probe.
    std::unordered_map<std::uint64_t, std::vector<std::vector<std::uint64_t>>>
        projectedInner;
    for (const auto& [pid, element] : Elements)
        if (!element.Root && !element.Inherited)
            projectedInner[element.Path.Elements.front()].push_back(
                InnerPath(element.Path).Elements);
    for (auto& [instance, paths] : projectedInner)
        std::sort(paths.begin(), paths.end());
    const auto isProjectedPathOf = [&](std::uint64_t instance,
                                       const SceneElementPath& inner)
    {
        const auto found = projectedInner.find(instance);
        return found != projectedInner.end()
            && std::binary_search(found->second.begin(), found->second.end(),
                                  inner.Elements);
    };

    std::erase_if(Records.Instances, [&](SceneInstanceRecord& record)
    {
        const auto harvest = byInstance.find(record.Id.Value);
        if (harvest == byInstance.end())
            return false;
        if (!harvest->second.RootSeen)
            return false; // never projected: nothing to fold, nothing to judge
        if (!harvest->second.RootAlive)
            return true; // the placement itself was deleted

        // The root's live transform is the placement, its live parent is the
        // record's parent, and its authored name is the record's name.
        if (const EntityId root =
                index.TryResolve(PersistentEntityId{ record.Id.Value });
            root.IsValid())
        {
            if (const Transform3f* local = Scene.TryGetLocalTransform(root))
                record.Placement = *local;
            record.Name.clear();
            if (const auto* name =
                    Registry_.Components.TryGet<EntityNameComponent>(root);
                name != nullptr)
            {
                record.Name = std::string(name->Value.View());
            }
            record.Parent = ParentIdOf(root);
        }

        RecordHarvest& fresh = harvest->second;
        const auto carryDangling = [&](auto& stored, auto& rebuilt)
        {
            for (auto& entry : stored)
                if (!isProjectedPathOf(record.Id.Value, entry.first))
                    rebuilt.push_back(std::move(entry));
            stored = std::move(rebuilt);
        };
        carryDangling(record.Patches, fresh.Patches);

        // A suppression's target is, by construction, not in the projection
        // (the resolver dropped it), so prior suppressions carry unless their
        // entity came back -- an undo of the delete re-projects it next load,
        // and its liveness this session is what fresh recorded.
        for (SceneElementPath& prior : record.Suppressed)
        {
            const bool freshHas = std::any_of(
                fresh.Suppressed.begin(), fresh.Suppressed.end(),
                [&](const SceneElementPath& path) { return path == prior; });
            if (!freshHas && !isProjectedPathOf(record.Id.Value, prior))
                fresh.Suppressed.push_back(std::move(prior));
        }
        record.Suppressed = std::move(fresh.Suppressed);

        // Records of entities the projection made or took in were harvested in
        // phase two, or their entity is gone; records it never saw carry.
        for (SceneAddedEntity& prior : record.AddedEntities)
            if (!Elements.contains(prior.Id.Value))
                fresh.AddedEntities.push_back(std::move(prior));
        record.AddedEntities = std::move(fresh.AddedEntities);
        return false;
    });
}

bool SceneInstanceProjection::IsMember(EntityId entity) const
{
    const ProjectedElement* element = SourceElementOf(entity);
    return element != nullptr && !element->Root && !element->Inherited;
}

bool SceneInstanceProjection::IsInherited(EntityId entity) const
{
    const ProjectedElement* element = ElementOf(entity);
    return element != nullptr && element->Inherited;
}

bool SceneInstanceProjection::IsRoot(EntityId entity) const
{
    const ProjectedElement* element = ElementOf(entity);
    return element != nullptr && element->Root;
}

SceneInstanceId SceneInstanceProjection::OwnerOf(EntityId entity) const
{
    const ProjectedElement* element = ElementOf(entity);
    if (element == nullptr || element->Path.Elements.empty() || element->Inherited)
        return {};
    return SceneInstanceId{ element->Path.Elements.front() };
}
