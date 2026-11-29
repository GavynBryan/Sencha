#pragma once

#include "EditorComponentAdapter.h"

#include <memory>

// An opening's rows beyond its fields: Link To Opening, which joins it to
// another opening with a world link (docs/zone/links.md, "Authoring").
[[nodiscard]] std::unique_ptr<IEditorComponentAdapter> MakeOpeningEditorAdapter();
