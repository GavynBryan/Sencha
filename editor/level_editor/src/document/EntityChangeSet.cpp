#include "EntityChangeSet.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"

#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/registry/Registry.h>

#include <algorithm>
#include <ranges>
#include <span>
#include <unordered_map>
#include <unordered_set>

namespace
{
    PersistentEntityId IdOf(const EditorDocument& document, EntityId entity)
    {
        const auto* id = document.GetRegistry().Components.TryGet<PersistentIdComponent>(entity);
        return id != nullptr ? id->Id : PersistentEntityId{};
    }

    EntityId Resolve(const EditorDocument& document, PersistentEntityId id)
    {
        const auto* index = document.GetRegistry().Components.TryGetResource<PersistentEntityIndex>();
        return index != nullptr ? index->TryResolve(id) : EntityId{};
    }
}

EntityChangeRecorder::EntityChangeRecorder(EditorDocument& document)
    : Document(document)
{
}

void EntityChangeRecorder::Touch(EntityId entity)
{
    const PersistentEntityId id = IdOf(Document, entity);
    if (!id.IsValid() || !Recorded.insert(id.Value).second)
        return;
    Changes.push_back({ id, Document.CaptureEntity(entity), std::nullopt });
}

void EntityChangeRecorder::Created(EntityId entity)
{
    const PersistentEntityId id = IdOf(Document, entity);
    if (!id.IsValid() || !Recorded.insert(id.Value).second)
        return;
    Changes.push_back({ id, std::nullopt, std::nullopt });
}

void EntityChangeRecorder::Placed(SceneInstanceId instance)
{
    if (std::ranges::find(PlacedInstances, instance) == PlacedInstances.end())
        PlacedInstances.push_back(instance);
}

void EntityChangeRecorder::Read(EntityId entity)
{
    const PersistentEntityId id = IdOf(Document, entity);
    if (!id.IsValid() || Recorded.contains(id.Value) || std::ranges::find(Reads, id, &EntityRead::Id) != Reads.end())
        return;
    Reads.push_back({ id, DigestOf(Document.CaptureEntity(entity)) });
}

EntityChangeSet EntityChangeRecorder::Finish() const
{
    EntityChangeSet set;
    for (const EntityRead& read : Reads)
        if (!Recorded.contains(read.Id.Value))
            set.Reads.push_back(read);
    for (const SceneInstanceId instance : PlacedInstances)
        if (const SceneInstanceRecord* record = Document.FindSceneInstance(instance))
            set.Instances.push_back({ instance, std::nullopt, *record });
    for (const EntityChange& recorded : Changes)
    {
        EntityChange change = recorded;
        if (const EntityId entity = Resolve(Document, change.Id); entity.IsValid())
            change.After = Document.CaptureEntity(entity);
        const bool unchanged = change.Before && change.After && DigestOf(*change.Before) == DigestOf(*change.After);
        if ((change.Before || change.After) && !unchanged)
            set.Changes.push_back(std::move(change));
    }
    return set;
}

namespace
{
    const std::optional<EntitySnapshot>& SideOf(const EntityChange& change, ChangeSetSide side)
    {
        return side == ChangeSetSide::After ? change.After : change.Before;
    }

    void RestoreOrOverwrite(EditorDocument& document, const EntityChange& change, const EntitySnapshot& wanted)
    {
        if (const EntityId entity = Resolve(document, change.Id); entity.IsValid())
            document.OverwriteEntity(entity, wanted);
        else
            (void)document.RestoreEntity(wanted);
    }

    using ChangesById = std::unordered_map<std::uint64_t, const EntityChange*>;

    // `id`, once, after its own parent, when the change set has it and wants it on `side`.
    void RestoreWithParents(EditorDocument& document, const ChangesById& changes, PersistentEntityId id,
                            ChangeSetSide side, std::unordered_set<std::uint64_t>& restored)
    {
        const auto found = changes.find(id.Value);
        if (found == changes.end() || !restored.insert(id.Value).second)
            return;
        const EntityChange& change = *found->second;
        const EntitySnapshot& wanted = *SideOf(change, side);
        RestoreWithParents(document, changes, wanted.ParentId, side, restored);
        RestoreOrOverwrite(document, change, wanted);
    }

    // A placement projects under the parent its record names, so a parent the same edit made is
    // put back before the placements are, and its own parent before it, however they were recorded.
    void RestoreParentsOf(EditorDocument& document, std::span<const SceneInstanceRecord> placements,
                          const EntityChangeSet& changes, ChangeSetSide side)
    {
        ChangesById wanted;
        for (const EntityChange& change : changes.Changes)
            if (SideOf(change, side))
                wanted.emplace(change.Id.Value, &change);
        std::unordered_set<std::uint64_t> restored;
        for (const SceneInstanceRecord& placement : placements)
            RestoreWithParents(document, wanted, placement.Parent, side, restored);
    }

    void ApplyInstances(EditorDocument& document, const EntityChangeSet& changes, ChangeSetSide side)
    {
        std::vector<SceneInstanceId> standing;
        std::vector<SceneInstanceRecord> wanted;
        for (const InstanceChange& change : changes.Instances)
        {
            standing.push_back(change.Id);
            if (const std::optional<SceneInstanceRecord>& record = side == ChangeSetSide::After ? change.After : change.Before)
                wanted.push_back(*record);
        }
        document.RemoveSceneInstances(standing);
        RestoreParentsOf(document, wanted, changes, side);
        document.RestoreSceneInstances(wanted);
    }
}

void ApplyEntityChangeSet(EditorDocument& document, const EntityChangeSet& changes, ChangeSetSide side)
{
    if (side == ChangeSetSide::After)
        ApplyInstances(document, changes, side);
    // Overwrites and creations in recorded order, so a parent exists before the
    // children that name it; deletions after, children first.
    for (const EntityChange& change : changes.Changes)
        if (const std::optional<EntitySnapshot>& wanted = SideOf(change, side))
            RestoreOrOverwrite(document, change, *wanted);
    for (const EntityChange& change : std::views::reverse(changes.Changes))
    {
        if (SideOf(change, side))
            continue;
        if (const EntityId entity = Resolve(document, change.Id); entity.IsValid())
            document.GetScene().DestroyEntity(entity);
    }
    if (side == ChangeSetSide::Before)
        ApplyInstances(document, changes, side);
    document.GetScene().RefreshDerivedTransforms();
    document.MarkDirty();
    document.AnnounceHandlesChanged();
}

std::optional<std::uint64_t> CurrentDigest(const EditorDocument& document, PersistentEntityId id)
{
    const EntityId entity = Resolve(document, id);
    if (!entity.IsValid())
        return std::nullopt;
    return DigestOf(document.CaptureEntity(entity));
}

std::vector<PersistentEntityId> ChangeSetConflicts(const EditorDocument& document,
                                                   const EntityChangeSet& changes)
{
    std::vector<PersistentEntityId> conflicts;
    for (const EntityChange& change : changes.Changes)
    {
        const std::optional<std::uint64_t> current = CurrentDigest(document, change.Id);
        const std::optional<std::uint64_t> before =
            change.Before ? std::optional<std::uint64_t>(DigestOf(*change.Before)) : std::nullopt;
        if (current != before)
            conflicts.push_back(change.Id);
    }
    for (const InstanceChange& change : changes.Instances)
        if ((document.FindSceneInstance(change.Id) != nullptr) != change.Before.has_value())
            conflicts.push_back(PersistentEntityId{ change.Id.Value });
    for (const EntityRead& read : changes.Reads)
        if (CurrentDigest(document, read.Id) != read.Digest && std::ranges::find(conflicts, read.Id) == conflicts.end())
            conflicts.push_back(read.Id);
    return conflicts;
}

void AppendChangeSet(EntityChangeSet& into, EntityChangeSet next)
{
    for (EntityChange& change : next.Changes)
    {
        const auto earlier = std::ranges::find(into.Changes, change.Id, &EntityChange::Id);
        if (earlier == into.Changes.end())
        {
            into.Changes.push_back(std::move(change));
            continue;
        }
        earlier->After = std::move(change.After);
        const bool never = !earlier->Before && !earlier->After;
        const bool unchanged = earlier->Before && earlier->After
            && DigestOf(*earlier->Before) == DigestOf(*earlier->After);
        if (never || unchanged)
            into.Changes.erase(earlier);
    }
    // A read keeps what the entity was when first relied on, unless the
    // change set changes it too, whose before already says so.
    for (const EntityRead& read : next.Reads)
        if (std::ranges::find(into.Reads, read.Id, &EntityRead::Id) == into.Reads.end()
            && std::ranges::find(into.Changes, read.Id, &EntityChange::Id) == into.Changes.end())
            into.Reads.push_back(read);
    for (InstanceChange& change : next.Instances)
    {
        const auto earlier = std::ranges::find(into.Instances, change.Id, &InstanceChange::Id);
        if (earlier == into.Instances.end())
        {
            into.Instances.push_back(std::move(change));
            continue;
        }
        earlier->After = std::move(change.After);
        if (!earlier->Before && !earlier->After)
            into.Instances.erase(earlier);
    }
}
