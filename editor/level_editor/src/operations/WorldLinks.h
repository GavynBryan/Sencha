#pragma once

#include "operations/EditorOperations.h"

#include <vector>

class LevelTarget;

// link.place_at: a link between two openings, an aperture fitted to each.
// docs/zone/links.md, "Authoring".
[[nodiscard]] std::vector<EditorOperationEntry> WorldLinkOperations(LevelTarget& level);
