#pragma once

#include "commands/ICommand.h"
#include "document/EntityChangeSet.h"
#include "selection/ISelectionContext.h" // SelectionSnapshot

#include <core/identity/Id.h>
#include <ecs/EntityId.h>

#include <functional>
#include <vector>

class EditorDocument;
class SelectionService;

// Makes what `build` puts into the document, entities and placed scenes alike, as one
// undoable step, and selects what it returns. The first Execute builds; a redo restores what
// that built, so identity is stable across the undo stack.
class BuildEntitiesCommand final : public ICommand
{
public:
    // Tells the recorder of everything it makes. Nothing returned is nothing made.
    using Builder = std::function<std::vector<EntityId>(EditorDocument&, EntityChangeRecorder&)>;

    BuildEntitiesCommand(Builder build, EditorDocument& document, SelectionService& selection);

    void Execute() override;
    void Undo() override;

private:
    Builder Build; // empty once it has run
    EditorDocument& Document;
    SelectionService& Selection;
    EntityChangeSet Made;
    std::vector<PersistentEntityId> Selected;
    SelectionSnapshot PreviousSelection;
};
