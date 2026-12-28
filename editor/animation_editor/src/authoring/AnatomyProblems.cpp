#include "authoring/AnatomyProblems.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyNames.h"
#include "text/SentenceStart.h"

#include <math/Angle.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string_view>

namespace
{
AnatomyProblem ProblemThatIt(std::size_t part, std::string_view name, const std::string& does)
{
    const std::string spoken = name.empty() ? "part without a name" : SpokenPartName(name);
    return { .Part = part, .Text = std::format("The {} {}.", spoken, does), .OnPart = SentenceStart(does) };
}

// Of the parts that hang from nothing the game takes the first as the body, and an editor the one that holds the most.
std::vector<AnatomyFault> FaultsByPart(const AnatomyData& body)
{
    std::vector<AnatomyFault> faults = FaultsOf(body);
    std::erase_if(faults, [](const AnatomyFault& fault) { return !fault.Part || fault.Kind == AnatomyFaultKind::Loose; });
    for (const std::size_t part : PartsToJoin(body))
        if (std::ranges::find(faults, std::optional(part), &AnatomyFault::Part) == faults.end())
            faults.push_back({ .Kind = AnatomyFaultKind::Loose, .Part = part, .Text = "hangs from nothing", .Field = {} });
    return faults;
}
} // namespace

std::string PastLimitText(const PastLimit& past, const PosedMoments& moments)
{
    return std::format("{:.0f}\xC2\xB0 past its limit, furthest in {}", ToDegrees(past.By), moments.When[past.At].Clip);
}

std::vector<AnatomyProblem> ProblemsOf(const AnatomyData& body, std::span<const std::optional<std::uint16_t>> bones,
                                       std::span<const UsedBend> used, const PosedMoments& moments)
{
    const std::vector<AnatomyFault> faults = FaultsByPart(body);
    std::vector<AnatomyProblem> problems;
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
    {
        const AnatomyPart& at = body.Parts[part];
        const auto fault = std::ranges::find(faults, std::optional(part), &AnatomyFault::Part);
        const bool loose = fault != faults.end() && fault->Kind == AnatomyFaultKind::Loose;
        if (fault != faults.end() && !(loose && !bones[part]))
        {
            problems.push_back(ProblemThatIt(part, at.Name, fault->Text));
            problems.back().Fault = fault->Kind;
        }
        else if (!bones[part])
            problems.push_back(ProblemThatIt(part, at.Name, std::format("is on {}, which is not one bone of this skeleton",
                                                                        at.Bone)));
        else if (const PastLimit past = PastLimitsOf(at.Joint, used[part]).Furthest())
        {
            problems.push_back(ProblemThatIt(part, at.Name, "bends " + PastLimitText(past, moments)));
            problems.back().Past = past;
        }
    }
    return problems;
}

std::vector<std::string> WideningTexts(const AnatomyJoint& from, const AnatomyJoint& to, const LeanNames& leans)
{
    struct Limit
    {
        std::string Name;
        float AnatomyJoint::* Of;
    };
    const bool cone = from.Kind == AnatomyJointKind::Cone;
    const bool round = IsRound(from) && IsRound(to);
    std::vector<Limit> limits{ { round ? std::string("leans") : std::format("leans {}", leans.Toward),
                                 &AnatomyJoint::Swing } };
    if (!round)
        limits.push_back({ std::format("leans {}", leans.Across), &AnatomyJoint::SwingAcross });
    limits.push_back({ cone ? "twists" : "bends", &AnatomyJoint::MaxTurn });
    limits.push_back({ cone ? "twists back" : "bends back", &AnatomyJoint::MinTurn });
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
