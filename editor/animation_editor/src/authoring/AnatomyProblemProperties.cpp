#include "authoring/AnatomyProblemProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyNames.h"

#include "data/DataDocument.h"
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

struct ListedProblem
{
    std::string Of;
    std::string Text;
    const AnatomyProblem* Worst = nullptr;
};

bool IsAlike(const AnatomyProblem& one, const AnatomyProblem& other)
{
    return (one.Past && other.Past) || one.OnPart == other.OnPart;
}

// A loose part is not among them: the row that joins it names it.
std::vector<ListedProblem> ListedProblems(const AnatomyReading& reading)
{
    std::vector<ListedProblem> listed;
    for (const AnatomyProblem& problem : reading.Problems)
    {
        if (problem.Fault == AnatomyFaultKind::Loose)
            continue;
        const std::optional<std::size_t> across = reading.Across[problem.Part];
        const AnatomyProblem* other = across ? reading.ProblemOf(*across) : nullptr;
        const bool pair = other != nullptr && IsAlike(problem, *other);
        if (pair && *across < problem.Part)
            continue;
        std::vector<std::string> names{ reading.Body.Parts[problem.Part].Name };
        if (pair)
            names.push_back(reading.Body.Parts[*across].Name);
        const AnatomyProblem& worst = pair && other->Past.By > problem.Past.By ? *other : problem;
        listed.push_back({ .Of = SentenceStart(SpokenPartNames(names)),
                           .Text = pair && worst.Past ? worst.Text : worst.OnPart, .Worst = &worst });
    }
    return listed;
}

} // namespace

void AnatomyProblemProperties::AppendRefusal(std::vector<PropertyNode>& nodes) const
{
    const DataDocument* document = Body.Subject.Document();
    if (document == nullptr || document->IsSemanticallyValid())
        return;
    const AnatomyData& body = Body.Reading().Body;
    std::vector<std::string> names;
    for (const AnatomyFault& fault : FaultsOf(body))
        if (!fault.Part)
            nodes.push_back(NoteProperty("refused", "Not used", "The game uses none of this body. " + fault.Text));
        else if (fault.Kind != AnatomyFaultKind::Loose)
            names.push_back(body.Parts[*fault.Part].Name);
    if (!names.empty())
        nodes.push_back(NoteProperty("faults", "Not used",
                                     std::format("The game uses none of this body until the {} {} put right.",
                                                 SpokenPartNames(names), names.size() == 1 ? "is" : "are")));
    else if (nodes.empty() && PartsToJoin(body).empty())
        nodes.push_back(NoteProperty("refused", "Not used",
                                     std::format("The game uses none of this body. {}",
                                                 document->ValidationErrors().front().Message)));
}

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
    std::vector<PropertyNode> nodes;
    AppendRefusal(nodes);
    AppendLoose(nodes);
    const std::vector<ListedProblem> listed = ListedProblems(Body.Reading());
    for (std::size_t at = 0; at < listed.size(); ++at)
    {
        nodes.push_back(NoteProperty(std::format("{}{}", kProblem, at), listed[at].Of, listed[at].Text));
        nodes.back().Descriptor.Verbs = { { .Id = "show", .Label = "Show" } };
    }
    return nodes;
}

PropertyEditResult AnatomyProblemProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    const AnatomyReading& reading = Body.Reading();
    if (key == kJoin && !PartsToJoin(reading.Body).empty() && JoinsEverything(Body.Keeping({})))
        return Body.Keep(Body.Keeping({})) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    const std::vector<ListedProblem> listed = ListedProblems(reading);
    const std::optional<PropertyKeyIndex> problem = ParsePropertyKeyIndex(key, kProblem);
    if (!problem || !problem->Rest.empty() || problem->Index >= listed.size() || verb != "show")
        return PropertyEditResult::Gone;
    const AnatomyProblem& shown = *listed[problem->Index].Worst;
    Body.Pick(shown.Part);
    if (shown.Past)
        Body.ShowMoment(Body.Character().Moments.When[shown.Past.At]);
    return PropertyEditResult::Applied;
}
