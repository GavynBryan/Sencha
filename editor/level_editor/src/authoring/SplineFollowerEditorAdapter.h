#pragma once

#include "authoring/EditorComponentAdapter.h"

#include <memory>

// Names its spline among those the level has, and shows where on it the follower starts.
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeSplineFollowerEditorAdapter();
