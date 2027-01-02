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

std::vector<AnatomyFault> LimbsAtFault(const AnatomyData& body)
{
    std::vector<AnatomyFault> faults = FaultsOf(body);
    std::erase_if(faults, [](const AnatomyFault& fault) { return fault.Kind != AnatomyFaultKind::Limb; });
    return faults;
}

// The first fault of each part that has one its card does not lead out of.
std::vector<AnatomyFault> PartsAtFault(const AnatomyData& body)
{
    std::vector<AnatomyFault> faults = FaultsOf(body);
    std::erase_if(faults, [](const AnatomyFault& fault) { return !fault.Part || IsLedOutOf(fault.Kind); });
    return faults;
}
} // namespace

std::string WhyRefused(const AnatomyData& before, const AnatomyData& after)
{
    if (const std::size_t had = ShapeCount(before), has = ShapeCount(after); has > kMostBodyParts && has > had)
        return WhyNoRoomForShapes(before, has - had);
    if (after.Parts.size() > kMostAnatomyParts && after.Parts.size() > before.Parts.size())
        return WhyNoRoomForParts(before, after.Parts.size() - before.Parts.size());
    if (const std::vector<AnatomyFault> limbs = LimbsAtFault(after); limbs.size() > LimbsAtFault(before).size())
        return "The game would refuse the body. " + limbs.back().Text;
    // By how many parts are at fault and not by their faults: putting one right may uncover another on the same part.
    const std::vector<AnatomyFault> had = PartsAtFault(before);
    const std::vector<AnatomyFault> has = PartsAtFault(after);
    if (has.size() <= had.size())
        return {};
    const auto wasSound = [&](const AnatomyFault& fault) {
        return std::ranges::none_of(had, [&](const AnatomyFault& old) {
            return before.Parts[*old.Part].Name == after.Parts[*fault.Part].Name;
        });
    };
    const auto added = std::ranges::find_if(has, wasSound);
    const AnatomyFault& fault = added != has.end() ? *added : has.front();
    return std::format("The game would refuse the body, because the {} {}.",
                       SpokenPartName(after.Parts[*fault.Part].Name), fault.Text);
}
