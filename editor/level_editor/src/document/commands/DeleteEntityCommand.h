#pragma once

#include "commands/ICommand.h"
#include "document/EntitySnapshot.h"
#include "document/EditorDocument.h"

#include <ecs/EntityId.h>

#include <memory>
#include <span>

class SelectionService;

// Deletes an entity and makes it undoable by capturing its full state (every
// registered component via the serializer registry, plus the brush sidecar mesh
// and view flags) on first Execute. A redo finds the entity by its identity,
// whichever step's undo last restored it.
class DeleteEntityCommand : public ICommand
{
public:
    DeleteEntityCommand(EntityId entity, EditorScene& scene, EditorDocument& document);

    void Execute() override;
    void Undo() override;

private:
    EntityId       Current; // the live id to delete; retargeted by Undo to the restored id
    EditorScene&    Scene;
    EditorDocument& Document;
    EntitySnapshot Snapshot;
    PersistentEntityId Identity;
    bool           Captured = false;
};

// Builds one undoable step that clears the selection (so a deleted entity's
// handle is not left selected) then deletes each given entity.
[[nodiscard]] std::unique_ptr<ICommand> MakeDeleteEntitiesCommand(
    std::span<const EntityId> entities, EditorScene& scene, EditorDocument& document,
    SelectionService& selection);
