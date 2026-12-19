#pragma once

#include "EditorComponentAdapter.h"

#include <memory>

// Components a character carries so the engine counts something for it. Their sections say what,
// since there is nothing in them to set.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeStrideCycleEditorAdapter();
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeImmersionEditorAdapter();
