#include "DeferredCreateBrushCommand.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "selection/SelectionService.h"

#include <utility>

DeferredCreateBrushCommand::DeferredCreateBrushCommand(
    EntityId entity, EntitySnapshot snapshot, EditorScene& scene, EditorDocument& document,
    SelectionService& selection, std::vector<SelectableRef> beforeSelection)
    : Created(scene, entity)
    , Snapshot(std::move(snapshot))
    , Scene(scene)
    , Document(document)
    , Selection(selection)
    , BeforeSelection(std::move(beforeSelection))
{
}

void DeferredCreateBrushCommand::Execute()
{
    if (!Adopted)
    {
        Adopted = true;
    }
    else
    {
        const EntityId entity = Document.RestoreEntity(Snapshot);
        Selection.SetSelection({ SelectableRef::EntitySelection(Scene.GetRegistry().Id, entity) });
    }
    Document.MarkDirty();
}

void DeferredCreateBrushCommand::Undo()
{
    Scene.DestroyEntity(Created.Live());
    Selection.SetSelection(BeforeSelection);
    Document.MarkDirty();
}
