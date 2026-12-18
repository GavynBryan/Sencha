#include "BuildEntitiesCommand.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "selection/SelectableRef.h"
#include "selection/SelectionService.h"

#include <utility>

BuildEntitiesCommand::BuildEntitiesCommand(Builder build, EditorDocument& document, SelectionService& selection)
    : Build(std::move(build))
    , Document(document)
    , Selection(selection)
{
}

void BuildEntitiesCommand::Execute()
{
    PreviousSelection = Selection.GetSnapshot();
    if (Build)
    {
        EntityChangeRecorder recorder(Document);
        for (const EntityId entity : std::exchange(Build, {})(Document, recorder))
            Selected.push_back(Document.GetScene().PersistentIdOf(entity));
        Made = recorder.Finish();
        if (!Made.Empty())
            Document.MarkDirty();
    }
    else if (!Made.Empty())
    {
        ApplyEntityChangeSet(Document, Made, ChangeSetSide::After);
    }
    if (Made.Empty())
        return;

    std::vector<SelectableRef> selection;
    for (const PersistentEntityId id : Selected)
        selection.push_back(SelectableRef::EntitySelection(Document.GetRegistry().Id,
                                                           Document.GetScene().EntityWithPersistentId(id)));
    Selection.SetSelection(std::move(selection));
}

void BuildEntitiesCommand::Undo()
{
    if (!Made.Empty())
        ApplyEntityChangeSet(Document, Made, ChangeSetSide::Before);
    Selection.ApplySnapshot(PreviousSelection);
}
