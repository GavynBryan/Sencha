#include "authoring/AnatomyProblems.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyNames.h"

#include <math/Angle.h>

#include <cmath>
#include <format>

namespace
{
// Less than this past a limit is not worth saying.
constexpr float kWorthSaying = ToRadians(1.0f);

AnatomyProblem PastItsLimit(std::size_t part, const std::string& spoken, const PastLimit& past,
                            const PosedMoments& moments)
{
    const std::string by = std::format("{:.0f}\xC2\xB0 past its limit", ToDegrees(past.By));
    const std::string& clip = moments.Clips[moments.ClipOf[past.At]];
    return { part, std::format("The {} bends {}, furthest in {}.", spoken, by, clip),
             std::format("Bends {}, furthest in {}", by, clip), true };
}
} // namespace

std::vector<AnatomyProblem> ProblemsOf(const AnatomyData& body, std::span<const std::optional<std::uint16_t>> bones,
                                       std::span<const UsedBend> used, const PosedMoments& moments)
{
    std::vector<AnatomyProblem> problems;
    const std::optional<std::size_t> root = RootPart(body);
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
    {
        const AnatomyPart& at = body.Parts[part];
        const std::string spoken = SpokenPartName(at.Name);
        if (!bones[part])
            problems.push_back({ part, std::format("The {}'s bone, {}, is not one bone of this skeleton.", spoken,
                                                   at.Bone), "Its bone is not on this skeleton" });
        else if (at.Shapes.empty())
            problems.push_back({ part, std::format("The {} has no shape. Delete it, and click there to add it again.",
                                                   spoken), "Has no shape" });
        else if (at.HangsFrom == kHangsFromNothing && part != root)
            problems.push_back({ part, std::format("The {} hangs from nothing.", spoken), "Hangs from nothing" });
        else if (const PastLimit past = PastLimitOf(at.Joint, used[part]); past.By > kWorthSaying)
            problems.push_back(PastItsLimit(part, spoken, past, moments));
    }
    return problems;
}

std::vector<std::string> WideningTexts(const AnatomyJoint& from, const AnatomyJoint& to)
{
    struct Limit
    {
        const char* Name;
        float AnatomyJoint::* Of;
    };
    const bool cone = from.Kind == AnatomyJointKind::Cone;
    const Limit limits[] = { { "leans", &AnatomyJoint::Swing },
                             { cone ? "twists" : "bends", &AnatomyJoint::MaxTurn },
                             { cone ? "twists back" : "bends back", &AnatomyJoint::MinTurn } };
    std::vector<std::string> texts;
    std::vector<std::string> named;
    for (const auto& [name, of] : limits)
        if (from.*of != to.*of)
        {
            texts.push_back(std::format("{:.0f}\xC2\xB0 \xE2\x86\x92 {:.0f}\xC2\xB0", std::abs(ToDegrees(from.*of)),
                                        std::abs(ToDegrees(to.*of))));
            named.push_back(std::format("{} {}", name, texts.back()));
        }
    return texts.size() > 1 ? named : texts;
}
