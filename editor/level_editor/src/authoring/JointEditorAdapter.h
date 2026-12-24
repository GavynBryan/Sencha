#pragma once

#include "authoring/EditorComponentAdapter.h"

#include <memory>

// Metres from a joint at which its angular limits are drawn.
inline constexpr float kJointLimitRadius = 0.5f;

// A placed joint: the rows its kind uses, its ends by reference, and the joint drawn.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeJointEditorAdapter();
