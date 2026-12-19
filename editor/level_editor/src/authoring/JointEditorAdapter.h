#pragma once

#include "authoring/EditorComponentAdapter.h"

#include <memory>

// A placed joint: the rows its kind uses, its ends by reference, and the joint drawn.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeJointEditorAdapter();
