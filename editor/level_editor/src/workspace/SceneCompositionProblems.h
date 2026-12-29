#pragma once

#include "problems/ProblemList.h"

#include <vector>

class EditorDocument;

// What a scene is built from that could not be used: a missing base, fragments that disagree, a change to something
// that is no longer there. The cook refuses a scene that has any.
[[nodiscard]] std::vector<Problem> SceneCompositionProblems(const EditorDocument& document, const DocumentRef& ref);
