#include "ReparentEntitiesCommand.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"

#include <world/transform/DerivedTransform.h>

#include <algorithm>
#include <utility>

ReparentEntitiesCommand::ReparentEntitiesCommand(std::span<const EntityId> entities,
                                                 EntityId newParent,
                                                 ReparentTransformRule rule,
                                                 EditorScene& scene,
                                                 EditorDocument& document,
                                                 bool reorder, EntityId insertBefore)
    : Scene(scene)
    , Document(document)
    , NewParent(scene, newParent)
    , Rule(rule)
    , Reorder(reorder)
    , InsertBefore(scene.PersistentIdOf(insertBefore))
{
    Entries.reserve(entities.size());
    for (EntityId entity : entities)
        Entries.push_back({ .Edited = { scene, entity }, .PreviousParent = { scene, scene.GetParent(entity) } });
}

void ReparentEntitiesCommand::Execute()
{
    // Capture once: redo replays the same previous-state record, so an
    // undo/redo cycle is exact rather than a fresh conversion of a conversion.
    if (!Captured)
    {
        for (Entry& entry : Entries)
        {
            const EntityId entity = entry.Edited.Live();
            entry.PreviousParent = { Scene, Scene.GetParent(entity) };
            if (const Transform3f* local = Scene.TryGetLocalTransform(entity))
                entry.PreviousLocal = *local;
            // Composed live, like the conversion that will consume it: the
            // derived component can be a refresh behind an edit made this frame.
            entry.World = ComposeWorldTransform(Scene.GetRegistry().Components, entity);
        }
        if (Reorder)
            for (const EntityId entity : Scene.GetAllEntities())
                PreviousOrder.push_back(Scene.PersistentIdOf(entity));
        Captured = true;
    }

    const EntityId parent = NewParent.Live();
    for (const Entry& entry : Entries)
    {
        // A same-parent entity is here only for its order; touching its
        // transform would replace an authored local with a recomputation.
        const EntityId entity = entry.Edited.Live();
        if (entry.PreviousParent.Live() == parent || !Scene.SetParent(entity, parent))
            continue;
        // The world value was captured against the old parentage; placing it
        // again under the new parent is exactly the no-visual-move contract.
        if (Rule == ReparentTransformRule::KeepWorld)
            Scene.SetWorldTransform(entity, entry.World);
    }

    if (Reorder)
        MoveBlock();
    Document.MarkDirty();
}

// The moved entities keep their previous relative order; the rest of the list
// keeps its order around the insertion point.
void ReparentEntitiesCommand::MoveBlock()
{
    std::vector<PersistentEntityId> moved;
    std::vector<PersistentEntityId> next;
    for (const PersistentEntityId id : PreviousOrder)
    {
        const bool moves = std::ranges::any_of(Entries, [&](const Entry& entry) {
            return Scene.PersistentIdOf(entry.Edited.Live()) == id;
        });
        (moves ? moved : next).push_back(id);
    }
    // No anchor (or an anchor inside the moved block): the block lands last.
    next.insert(std::ranges::find(next, InsertBefore), moved.begin(), moved.end());
    RestoreOrder(next);
}

void ReparentEntitiesCommand::RestoreOrder(std::span<const PersistentEntityId> order)
{
    std::vector<EntityId> live;
    live.reserve(order.size());
    for (const PersistentEntityId id : order)
        live.push_back(Scene.EntityWithPersistentId(id));
    (void)Scene.SetEntityOrder(live);
}

void ReparentEntitiesCommand::Undo()
{
    const EntityId parent = NewParent.Live();
    for (auto it = Entries.rbegin(); it != Entries.rend(); ++it)
    {
        const EntityId entity = it->Edited.Live();
        const EntityId previous = it->PreviousParent.Live();
        if (previous != parent && Scene.SetParent(entity, previous))
            Scene.SetTransform(entity, it->PreviousLocal);
    }
    if (Reorder)
        RestoreOrder(PreviousOrder);
    Document.MarkDirty();
}

ReparentTargets ResolveReparentTargets(std::span<const EntityId> entities, EntityId newParent,
                                       const EditorScene& scene, const EditorDocument& document, bool reorder)
{
    ReparentTargets targets;
    for (EntityId entity : entities)
    {
        if (!scene.HasEntity(entity))
            continue;
        if (document.IsSourced(entity))
            return { {}, ReparentRefusal::PlacementMember };
        if (newParent.IsValid() && (newParent == entity || scene.IsAncestorOf(entity, newParent)))
            return { {}, ReparentRefusal::Cycle };
        // Already in place is a no-op -- unless the reparent is also an order,
        // where staying under the same parent is the point.
        if (!reorder && scene.GetParent(entity) == newParent)
            continue;
        // Reparenting both an entity and its ancestor would flatten the pair
        // instead of moving the branch.
        const bool ridesAlong = std::ranges::any_of(entities, [&](EntityId other) {
            return other != entity && scene.IsAncestorOf(other, entity);
        });
        if (!ridesAlong)
            targets.Entities.push_back(entity);
    }
    return targets;
}

std::unique_ptr<ICommand> MakeReparentEntitiesCommand(std::span<const EntityId> entities,
                                                      EntityId newParent,
                                                      ReparentTransformRule rule,
                                                      EditorScene& scene,
                                                      EditorDocument& document,
                                                      bool reorder, EntityId insertBefore)
{
    ReparentTargets targets = ResolveReparentTargets(entities, newParent, scene, document, reorder);
    if (targets.Refusal != ReparentRefusal::None || targets.Entities.empty())
        return nullptr;
    return std::make_unique<ReparentEntitiesCommand>(targets.Entities, newParent, rule, scene,
                                                     document, reorder, insertBefore);
}
