#pragma once

#include "operations/EditorOperations.h"

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>

#include <span>
#include <vector>

class EditorDocument;
class EntityChangeRecorder;
class LevelTarget;

struct EntityMove
{
    EntityId    Entity;
    Transform3f World;
};

// Places each entity at its world transform, telling `recorder` what it
// touches: the move an operation and a gizmo drag both make.
void MoveEntities(EditorDocument& document, EntityChangeRecorder& recorder, std::span<const EntityMove> moves);

// The operations that change a level, each one mutation of `target`, which
// must outlive their registration.
[[nodiscard]] std::vector<EditorOperationEntry> LevelMutationOperations(LevelTarget& target);
