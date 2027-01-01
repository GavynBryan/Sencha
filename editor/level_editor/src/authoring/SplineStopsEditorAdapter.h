#pragma once

#include "authoring/EditorComponentAdapter.h"

#include <memory>

// Names the stops of a spline, and slides each along it by a handle.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeSplineStopsEditorAdapter();
