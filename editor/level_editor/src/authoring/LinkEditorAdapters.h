#pragma once

#include "EditorComponentAdapter.h"

#include <memory>

// How a spatial link is authored on the objects that make it: the aperture at
// each end, the link in the world scene, and an opening a link can be made
// from. docs/zone/links.md, "Authoring".
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeLinkApertureEditorAdapter();
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeWorldLinkEditorAdapter();
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeOpeningLinkEditorAdapter();
