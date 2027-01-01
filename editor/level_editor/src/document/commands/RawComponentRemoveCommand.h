#pragma once

#include "commands/ICommand.h"
#include "document/EditorDocument.h"
#include "document/EntityByIdentity.h"

#include <core/json/JsonValue.h>
#include <world/serialization/IComponentSerializer.h>

// Removes a component from an entity, undoably. Capture/restore go through the
// serializer round-trip (asset fields persist as stable paths, not handles), so
// the typed Remove releases asset refs and Undo's Load re-resolves them: refcount-
// balanced for any component, with no type named here.
class RawComponentRemoveCommand : public ICommand
{
public:
    RawComponentRemoveCommand(EntityId entity, IComponentSerializer& serializer,
                              EditorScene& scene, EditorDocument& document)
        : Edited(scene, entity)
        , Serializer(serializer)
        , Scene(scene)
        , Document(document)
    {
    }

    void Execute() override
    {
        const EntityId entity = Edited.Live();
        if (!Scene.HasEntity(entity))
            return;
        Snapshot = Document.CaptureComponent(entity, Serializer);
        Serializer.Remove(entity, Scene.GetRegistry());
        Document.MarkDirty();
    }

    void Undo() override
    {
        Document.RestoreComponent(Edited.Live(), Serializer, Snapshot);
        Document.MarkDirty();
    }

private:
    EntityByIdentity      Edited;
    IComponentSerializer& Serializer;
    EditorScene&           Scene;
    EditorDocument&        Document;
    JsonValue             Snapshot;
};
