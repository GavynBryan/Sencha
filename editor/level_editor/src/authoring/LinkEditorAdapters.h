#pragma once

#include "EditorComponentAdapter.h"

#include <memory>

// How a spatial link is authored on the objects that make it: the aperture at
// each end and the link in the world scene. docs/zone/links.md, "Authoring".
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeLinkApertureEditorAdapter();
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeWorldLinkEditorAdapter();
