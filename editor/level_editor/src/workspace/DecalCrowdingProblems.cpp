#include "DecalCrowdingProblems.h"

#include "LevelLocation.h"
#include "document/EditorDocument.h"
#include "document/EntityLabel.h"

#include <format>
#include <utility>

std::vector<Problem> DecalCrowdingProblems::Problems(const EditorDocument& document, const DocumentRef& ref,
                                                    const MaterialCache& materials)
{
    std::vector<DecalPlacement> decals = VisibleDecalsOf(document);
    std::erase_if(decals, [&](const DecalPlacement& decal) {
        return FaultInView(decal, materials) != DecalFault::None;
    });
    if (decals != Checked)
    {
        Checked = std::move(decals);
        Crowded = CrowdedDecalsOf(Checked);
    }
    std::vector<Problem> problems;
    for (const CrowdedDecal& decal : Crowded)
        problems.push_back({
            .Severity = ProblemSeverity::Warning,
            .Message = std::format("{} lies over {} other decals at one place, and more than {} is slow to draw",
                                   EntityLabel(document, decal.Entity), decal.Under, kMostDecalsUnderOne),
            .Location = EntityLocationKey(document.GetScene(), decal.Entity),
            .Document = ref,
        });
    return problems;
}
