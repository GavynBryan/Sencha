#pragma once

#include "EditorComponentAdapter.h"

// A selected decal's box, with a handle on each side of it.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeDecalEditorAdapter();
