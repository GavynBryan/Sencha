#include "authoring/AnatomyRefusal.h"

#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyRoom.h"

#include <anatomy/AnatomyData.h>

#include <algorithm>
#include <format>
#include <vector>

namespace
{
bool IsLedOutOf(AnatomyFaultKind kind)
{
    return kind == AnatomyFaultKind::Loose || kind == AnatomyFaultKind::NoParts;
}
} // namespace

std::string WhyRefused(const AnatomyData& before, const AnatomyData& after)
{
    if (const std::size_t had = ShapeCount(before), has = ShapeCount(after); has > kMostBodyParts && has > had)
        return WhyNoRoomForShapes(before, has - had);
    if (after.Parts.size() > kMostAnatomyParts && after.Parts.size() > before.Parts.size())
        return WhyNoRoomForParts(before, after.Parts.size() - before.Parts.size());
    const std::vector<AnatomyFault> had = FaultsOf(before);
    const std::vector<AnatomyFault> has = FaultsOf(after);
    for (const AnatomyFault& fault : has)
        if (fault.Part && !IsLedOutOf(fault.Kind)
            && std::ranges::count(has, fault.Kind, &AnatomyFault::Kind)
                   > std::ranges::count(had, fault.Kind, &AnatomyFault::Kind))
            return std::format("The game would refuse the body, because the {} {}.",
                               SpokenPartName(after.Parts[*fault.Part].Name), fault.Text);
    return {};
}
