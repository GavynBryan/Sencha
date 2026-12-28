// Placing, restoring, removing and breaking scene instances: the document's
// authoring API over its instance records. The projection those records expand
// into is SceneInstanceProjection's; what is here is the record keeping and the
// dirty state, which belong to the document.

#include "EditorDocument.h"

#include "scene_source/SceneSourcePaths.h"

#include <algorithm>
#include <format>
#include <string>
#include <utility>
#include <vector>

void EditorDocument::MintMissingInstanceIds()
{
    if (Projection.MintMissingIds())
        MarkDirty();
}

std::string EditorDocument::SourceAssetPath() const
{
    if (FilePath.empty())
        return {};
    return MakeSceneSourcePath(Projection.ContentRoots(), FilePath);
}

std::string EditorDocument::PlaceInProject() const
{
    const std::string asset = SourceAssetPath();
    return asset.empty() ? std::string(GetDisplayName()) : std::string(ContentRelativePath(asset));
}

void EditorDocument::SetEnvelope(const SceneEnvelope& envelope)
{
    const bool composesAlike = envelope.Extends == Retained_.Extends && envelope.Includes == Retained_.Includes;
    Projection.Harvest();
    static_cast<SceneEnvelope&>(Retained_) = envelope;
    if (!composesAlike)
        Projection.Rebuild();
    MarkDirty();
}

bool EditorDocument::CanBuildFrom(std::string_view source, std::string& error)
{
    const std::string own = SourceAssetPath();
    SceneSourceCache& sources = Projection.Sources();
    const SceneSourceDocument* document = sources.Find(source);
    if (document == nullptr)
    {
        error = sources.LastError();
        return false;
    }
    const std::optional<SceneCompositionResult> composed = ResolveSceneComposition(*document, sources, &error);
    if (!composed.has_value())
        return false;
    if (own.empty() || (own != source && std::ranges::find(composed->Sources, own) == composed->Sources.end()))
        return true;
    error = std::format("'{}' is itself built from this scene", source);
    return false;
}

bool EditorDocument::CanPlaceSceneSource(std::string_view source, std::string* error)
{
    std::string why;
    if (const std::string own = SourceAssetPath(); !own.empty() && own == source)
        why = "a scene is not placed inside itself";
    else if (SceneSourceCache& sources = Projection.Sources(); sources.Find(source) == nullptr)
        why = sources.LastError();
    else if (sources.Find(source)->Abstract)
        why = "'" + std::string(source) + "' is abstract: it is extended or included, never placed";
    if (error != nullptr)
        *error = why;
    return why.empty();
}

SceneInstanceId EditorDocument::PlaceSceneInstance(std::string source,
                                                   const Transform3f& placement,
                                                   PersistentEntityId parent,
                                                   std::string* error)
{
    const std::vector<SceneInstanceId> placed = PlaceSceneInstances(source, { &placement, 1 }, parent, error);
    return placed.empty() ? SceneInstanceId{} : placed.front();
}

std::vector<SceneInstanceId> EditorDocument::PlaceSceneInstances(const std::string& source,
                                                                 std::span<const Transform3f> placements,
                                                                 PersistentEntityId parent,
                                                                 std::string* error)
{
    if (!CanPlaceSceneSource(source, error))
        return {};

    std::vector<SceneInstanceId> placed;
    placed.reserve(placements.size());
    for (const Transform3f& placement : placements)
    {
        SceneInstanceRecord record;
        record.Id = SceneInstanceId{ Scene.MintPersistentId().Value };
        record.Parent = parent;
        record.Source = source;
        record.Placement = placement;
        placed.push_back(record.Id);
        Retained_.Instances.push_back(std::move(record));
    }

    // Minting an id for every path the source contributes is the authoring act
    // that makes the placement real, and it re-projects on its way out.
    if (Projection.MintMissingIds())
        MarkDirty();

    // By id, never by position: the mint's rebuild harvests, and the record's
    // survival is the placement's success.
    const auto survived = [this](SceneInstanceId id) { return FindSceneInstance(id) != nullptr; };
    if (std::ranges::all_of(placed, survived))
        return placed;
    if (error != nullptr)
        *error = "the placement did not survive projection";
    RemoveSceneInstances(placed);
    return {};
}

const SceneInstanceRecord* EditorDocument::FindSceneInstance(SceneInstanceId id) const
{
    for (const SceneInstanceRecord& record : Retained_.Instances)
        if (record.Id == id)
            return &record;
    return nullptr;
}

void EditorDocument::RestoreSceneInstances(std::span<const SceneInstanceRecord> records)
{
    const std::size_t before = Retained_.Instances.size();
    for (const SceneInstanceRecord& record : records)
        if (FindSceneInstance(record.Id) == nullptr)
            Retained_.Instances.push_back(record);
    if (Retained_.Instances.size() == before)
        return;
    MarkDirty();
    Projection.Rebuild();
}

bool EditorDocument::RemoveSceneInstance(SceneInstanceId id, SceneInstanceRecord* removed)
{
    // Harvest first so the captured record carries every unsaved edit; that is
    // what makes an undo of the removal restore the placement as it was.
    Projection.Harvest();
    const SceneInstanceRecord* found = FindSceneInstance(id);
    if (found == nullptr)
        return false;
    if (removed != nullptr)
        *removed = *found;
    RemoveSceneInstances({ &id, 1 });
    return true;
}

void EditorDocument::RemoveSceneInstances(std::span<const SceneInstanceId> ids)
{
    Projection.Harvest();
    const auto isGoing = [ids](const SceneInstanceRecord& record) { return std::ranges::find(ids, record.Id) != ids.end(); };
    if (std::erase_if(Retained_.Instances, isGoing) == 0)
        return;
    MarkDirty();
    Projection.Rebuild();
}

bool EditorDocument::BreakSceneInstance(SceneInstanceId id, SceneInstanceRecord* broken)
{
    // The record must say everything the live entities do, because undo will
    // rebuild the placement from it.
    Projection.Harvest();
    const auto found = std::find_if(Retained_.Instances.begin(),
                                    Retained_.Instances.end(),
                                    [&](const SceneInstanceRecord& record)
                                    { return record.Id == id; });
    if (found == Retained_.Instances.end())
        return false;
    if (broken != nullptr)
        *broken = *found;

    // The live entities stay exactly as they are; they simply stop being a
    // projection. Everything the placement contributed -- nested content
    // included -- becomes plain local entities of this document.
    std::vector<EntityId> members;
    for (const EntityId entity : Scene.GetAllEntities())
        if (Projection.OwnerOf(entity) == id)
            members.push_back(entity);
    OwnCleanupGroups(members);
    Projection.Forget(id);
    Retained_.Instances.erase(found);
    MarkDirty();
    return true;
}

std::string EditorDocument::SceneInstanceSourceOf(EntityId entity) const
{
    const SceneInstanceId owner = Projection.OwnerOf(entity);
    if (!owner.IsValid())
        return {};
    const SceneInstanceRecord* record = FindSceneInstance(owner);
    return record != nullptr ? record->Source : std::string{};
}
