#pragma once

#include "problems/ProblemList.h"

#include <vector>

class EditorDocument;

// Every brush the cutters could not cut, as the problem list shows it: named,
// located at the brush, an error when the input can never cut.
[[nodiscard]] std::vector<Problem> BrushCutProblems(const EditorDocument& document, const DocumentRef& ref);
