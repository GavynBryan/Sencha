#pragma once

#include "EditorComponentAdapter.h"

#include <memory>

// What an entity sets the parameters of the graph it runs to, below the graph itself.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeLogicGraphEditorAdapter();
