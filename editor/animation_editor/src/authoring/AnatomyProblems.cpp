#include "authoring/AnatomyProblems.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyNames.h"

#include <anatomy/AnatomyData.h>
#include <anim/Skeleton.h>
#include <anim/SkeletonJointNames.h>
#include <math/Angle.h>

#include <cmath>
#include <format>
#include <optional>

namespace
{
// Less than this past a limit is not worth saying.
constexpr float kWorthSaying = ToRadians(1.0f);

// "20° past its limit"; empty for one the clips keep within it.
std::string PastItsLimit(const AnatomyPart& part, std::span<const Quatf> turns)
{
    const float past = PastLimit(part.Joint, turns);
    return past > kWorthSaying ? std::format("{:.0f}\xC2\xB0 past its limit", ToDegrees(past)) : std::string{};
}
} // namespace

std::vector<AnatomyProblem> ProblemsOf(const AnatomyData& body, const SkeletonData& skeleton,
                                       const PosedMoments& moments)
{
    std::vector<AnatomyProblem> problems;
    const SkeletonJointNames names(skeleton);
    const std::optional<std::size_t> root = RootPart(body);
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
    {
        const AnatomyPart& at = body.Parts[part];
        const std::string spoken = SpokenPartName(at.Name);
        const SkeletonJointNames::Match bone = names.Find(at.Bone);
        if (bone.Result != SkeletonJointNames::Status::Found)
        {
            problems.push_back({ part, std::format("The {}'s bone, {}, is not one bone of this skeleton.", spoken,
                                                   at.Bone), "Not on this skeleton" });
            continue;
        }
        if (at.Shapes.empty())
        {
            problems.push_back({ part, std::format("The {} has no shape. Delete it, and click there to add it again.",
                                                   spoken), "Has no shape" });
            continue;
        }
        if (at.HangsFrom == kHangsFromNothing)
        {
            if (part != root)
                problems.push_back({ part, std::format("The {} hangs from nothing.", spoken), "Hangs from nothing" });
            continue;
        }
        const SkeletonJointNames::Match held = names.Find(body.Parts[static_cast<std::size_t>(at.HangsFrom)].Bone);
        if (held.Result != SkeletonJointNames::Status::Found)
            continue;
        if (const std::string past = PastItsLimit(at, TurnsAgainst(moments, bone.Joint, held.Joint)); !past.empty())
            problems.push_back({ part, std::format("The {}'s clips bend it {}.", spoken, past),
                                 std::format("Clips bend it {}", past) });
    }
    return problems;
}
