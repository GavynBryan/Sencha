#pragma once

#include "commands/ICommand.h"
#include "document/EditorDocument.h"

#include <world/identity/PersistentEntityIndex.h>

// Severs a placement into plain local entities, undoably: undo destroys the
// severed entities and rebuilds the placement from the record captured at the
// break, edits included.
class BreakSceneInstanceCommand : public ICommand
{
public:
    BreakSceneInstanceCommand(SceneInstanceId instance, EditorDocument& document)
        : Instance(instance)
        , Document(document)
    {
    }

    void Execute() override
    {
        GroupsBefore = Document.GetCleanupGroups();
        (void)Document.BreakSceneInstance(Instance, &Record);
    }

    void Undo() override
    {
        if (!Record.Id.IsValid())
            return;
        // The severed entities are exactly the record's contribution; the
        // root's subtree is all of them, nested content included.
        const auto* index = Document.GetRegistry()
                                .Components.TryGetResource<PersistentEntityIndex>();
        if (index != nullptr)
        {
            const EntityId root =
                index->TryResolve(PersistentEntityId{ Record.Id.Value });
            if (root.IsValid())
                Document.GetScene().DestroySubtree(root);
        }
        Document.SetCleanupGroups(GroupsBefore);
        Document.RestoreSceneInstances({ &Record, 1 });
    }

private:
    SceneInstanceId Instance;
    EditorDocument& Document;
    SceneInstanceRecord Record;
    CleanupGroups GroupsBefore;
};
