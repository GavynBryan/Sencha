#pragma once

#include "authoring/EditorComponentAdapter.h"

#include <memory>

// A spline's points as rows: where each stands, the handles that bend the curve through it, and its roll.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeSplineEditorAdapter();
