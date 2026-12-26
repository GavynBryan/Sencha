#include "authoring/AnatomyProblemProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyNames.h"

#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "text/SentenceStart.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace
{
constexpr std::string_view kProblem = "problem.";
constexpr std::string_view kJoin = "join";

// The parts that keep a body from being one: every loose one but that which holds the most.
std::vector<std::size_t> PartsToJoin(const AnatomyData& body)
{
    std::vector<std::size_t> loose = LooseParts(body);
    if (const std::optional<std::size_t> root = RootPart(body))
        std::erase(loose, *root);
    return loose;
}

bool JoinsEverything(const AnatomyKeeping& joined)
{
    return joined.HasRoom && LooseParts(joined.Body).size() == 1;
}

std::string JoinLabel(const AnatomyKeeping& joined, const std::vector<std::size_t>& loose)
{
    if (joined.Joining.size() == 1)
        return std::format("Keep the {}", SpokenPartName(joined.Body.Parts[joined.Joining.front()].Name));
    if (!joined.Joining.empty())
        return std::format("Keep the {} Between", joined.Joining.size());
    if (loose.size() > 1)
        return "Join Them";
    const auto held = static_cast<std::size_t>(joined.Body.Parts[loose.front()].HangsFrom);
    return std::format("Hang It from the {}", SpokenPartName(joined.Body.Parts[held].Name));
}
} // namespace

void AnatomyProblemProperties::AppendLoose(std::vector<PropertyNode>& nodes) const
{
    const AnatomyData& body = Body.Reading().Body;
    const std::vector<std::size_t> loose = PartsToJoin(body);
    if (loose.empty())
        return;
    std::vector<std::string> names;
    for (const std::size_t part : loose)
        names.push_back(body.Parts[part].Name);
    const AnatomyKeeping& joined = Body.Keeping({});
    std::string text = std::format("The game uses none of this body until the {} {} joined to the rest.",
                                   SpokenPartNames(names), names.size() == 1 ? "is" : "are");
    if (!JoinsEverything(joined))
        text += std::format(" Pick {} and drag the end of its line onto the part it hangs from.",
                            names.size() == 1 ? "it" : "each");
    nodes.push_back(NoteProperty("loose", "Not used", std::move(text)));
    if (!JoinsEverything(joined))
        return;
    nodes.push_back(NoteProperty(std::string(kJoin), "", ""));
    nodes.back().Descriptor.Verbs = { { .Id = std::string(kJoin), .Label = JoinLabel(joined, loose) } };
}

std::vector<PropertyNode> AnatomyProblemProperties::Nodes() const
{
    const AnatomyReading& reading = Body.Reading();
    std::vector<PropertyNode> nodes;
    AppendLoose(nodes);
    for (std::size_t problem = 0; problem < reading.Problems.size(); ++problem)
    {
        const AnatomyProblem& at = reading.Problems[problem];
        nodes.push_back(NoteProperty(std::format("{}{}", kProblem, problem),
                                     SentenceStart(SpokenPartName(reading.Body.Parts[at.Part].Name)), at.OnPart));
        nodes.back().Descriptor.Verbs = { { .Id = "show", .Label = "Show" } };
    }
    return nodes;
}

PropertyEditResult AnatomyProblemProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    const AnatomyReading& reading = Body.Reading();
    if (key == kJoin && !PartsToJoin(reading.Body).empty() && JoinsEverything(Body.Keeping({})))
        return Body.Keep(Body.Keeping({})) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    const std::optional<PropertyKeyIndex> problem = ParsePropertyKeyIndex(key, kProblem);
    if (!problem || !problem->Rest.empty() || problem->Index >= reading.Problems.size() || verb != "show")
        return PropertyEditResult::Gone;
    Body.Pick(reading.Problems[problem->Index].Part);
    return PropertyEditResult::Applied;
}
