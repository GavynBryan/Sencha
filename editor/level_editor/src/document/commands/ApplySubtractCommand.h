#pragma once

#include "commands/ICommand.h"

#include <ecs/EntityId.h>

#include <memory>

class EditorDocument;
class EditorScene;
class SelectionService;

// Makes a cutter's cuts permanent, as one undoable step
// (docs/plans/brush-subtract-and-cook-cleanup.md, section 4.7). Each brush the
// cutter cuts or opens gets its own record (detached first if shared) holding
// its pieces flattened and cut by that cutter alone, with an empty stack:
// other cutters keep cutting it, and an arrayed brush's array is baked.
//  - A brush it removes all of is deleted, and so is an outward cutter; their
//    children move to the nearest parent left, where they stand. A member a
//    placed scene brings cannot be deleted, so it is left empty.
//  - An Inner cutter draws a passage, so it stays: it is flattened too,
//    opened by the brushes it opened, and is an ordinary brush from then on.
// Every cut is computed when the command is made, so redo replays exactly
// what the first execute did. Null when `cutter` is not a cutter or cuts
// nothing.
[[nodiscard]] std::unique_ptr<ICommand> MakeApplySubtractCommand(EntityId cutter, EditorScene& scene,
                                                                 EditorDocument& document,
                                                                 SelectionService& selection);
