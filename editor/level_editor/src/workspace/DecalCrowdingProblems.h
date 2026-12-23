#pragma once

#include "document/DecalCrowding.h"
#include "problems/ProblemList.h"

#include <vector>

class EditorDocument;
class MaterialCache;

// Each decal that lies over too many others, as the problem list shows it: a warning, located at the decal.
class DecalCrowdingProblems
{
public:
    // Judges the decals that are drawn, and works them out again only when one changed since the last call.
    [[nodiscard]] std::vector<Problem> Problems(const EditorDocument& document, const DocumentRef& ref,
                                                const MaterialCache& materials);

private:
    std::vector<DecalPlacement> Checked;
    std::vector<CrowdedDecal> Crowded;
};
