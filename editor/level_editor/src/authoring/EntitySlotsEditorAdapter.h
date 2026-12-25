#pragma once

#include "EditorComponentAdapter.h"

#include <memory>

// Fills an entity's slots: a row for each, by name.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeEntitySlotsEditorAdapter();
