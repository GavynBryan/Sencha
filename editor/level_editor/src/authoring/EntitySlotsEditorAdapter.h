#pragma once

#include "EditorComponentAdapter.h"

#include <memory>

// Who fills an entity's slots: a row for each its graph declares, offering only what that asks for, and any
// others by name for its responses.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeEntitySlotsEditorAdapter();
