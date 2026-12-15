#pragma once

#include "document/CleanupGroups.h"
#include "document/EntitySnapshot.h"

#include "commands/ICommand.h"

#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <zone/ZoneId.h>

#include <memory>
#include <optional>
#include <span>
#include <vector>

class EditorDocument;
class SelectionService;
class WorldDocument;

// Moves entities between two zone documents by capture/destroy/restore: the
// snapshot path already carries every registered component, the brush mesh
// sidecar entry, and the view flags, so a move is a delete in one document and
// a restore in the other. Restore into the target mints fresh BrushIds (ids
// are per-document); undo re-seats the originals in the source. Moving one
// placement of an instanced brush un-instances the moved copy: mesh sharing is
// per-document state and does not survive the crossing. A brush's cleanup
// group crosses by name: the target lists it, in the same undoable step, when
// it has none of that name.
class MoveEntitiesToZoneCommand : public ICommand
{
public:
    MoveEntitiesToZoneCommand(std::span<const EntityId> entities,
                              EditorDocument& source, EditorDocument& target);

    void Execute() override;   // capture once; destroy in source; restore in target (fresh mesh ids)
    void Undo() override;      // destroy in target; restore in source (original mesh ids re-seated)

private:
    EditorDocument& Source;
    EditorDocument& Target;
    std::vector<EntitySnapshot> Snapshots;
    // Identities are unique across the world, so they find the entities in
    // whichever document holds them, whatever handles restores gave them.
    std::vector<PersistentEntityId> Ids;
    // The cleanup group of each of Ids, in the source's terms; none for a
    // brush that cleans in no group.
    std::vector<std::optional<CleanupGroup>> Groups;
    CleanupGroups TargetGroupsBefore;
    bool Captured = false;
};

// The user-facing assembly: SelectCommand(clear) first, then the move, then
// the zone of every link end that moved, as one CompositeCommand (the
// MakeDeleteEntitiesCommand pattern). Returns nullptr and
// logs when the move is refused:
//   - the document is not in world mode,
//   - target names no open zone (loading it as context is an explicit prior step),
//   - target is the focus zone's own id: the entities are already there,
//   - the entity list is empty.
[[nodiscard]] std::unique_ptr<ICommand> MakeMoveEntitiesToZoneCommand(
    std::span<const EntityId> entities, WorldDocument& world, ZoneId target,
    SelectionService& selection);
