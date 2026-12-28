#pragma once

#include "document/EditorScene.h"

// The entity a step of the undo history changes. Undoing a delete, or composing the scene again, brings an entity
// back under another handle but the same identity, so a step finds it anew each time it runs.
class EntityByIdentity
{
public:
    EntityByIdentity(const EditorScene& scene, EntityId entity)
        : Scene(&scene)
        , Handle(entity)
        , Identity(scene.PersistentIdOf(entity))
    {
    }

    // Invalid while nothing in the scene has the identity.
    [[nodiscard]] EntityId Live() const
    {
        return Identity.IsValid() ? Scene->EntityWithPersistentId(Identity) : Handle;
    }

private:
    const EditorScene* Scene;
    EntityId Handle;
    PersistentEntityId Identity;
};
