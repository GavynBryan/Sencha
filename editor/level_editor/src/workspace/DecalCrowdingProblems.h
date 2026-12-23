#pragma once

#include "document/DecalCrowding.h"
#include "problems/ProblemList.h"

#include <vector>

class EditorDocument;

// Each decal that lies over too many others, as the problem list shows it: a warning, located at the decal.
class DecalCrowdingProblems
{
public:
    // Works them out again only when a visible decal changed since the last call.
    [[nodiscard]] std::vector<Problem> Problems(const EditorDocument& document, const DocumentRef& ref);

private:
    std::vector<DecalPlacement> Checked;
    std::vector<CrowdedDecal> Crowded;
};
