#include "authoring/AnatomyPartProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyMirror.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomySidesProperty.h"
#include "authoring/AnatomyWriting.h"

#include "properties/SettingProperties.h"
#include "text/SentenceStart.h"

#include <core/text/JoinText.h>

#include <algorithm>
#include <format>
#include <functional>
#include <iterator>
#include <utility>

namespace
{
constexpr std::string_view kWiden = "widen";
constexpr std::string_view kEdited = "edited";
constexpr std::string_view kProblem = "problem";

// What can be done at once about a fault the game refuses the body for.
struct Mending
{
    AnatomyFaultKind Of;
    const char* Label;
};
constexpr Mending kMendings[] = { { AnatomyFaultKind::Joint, "Guess Its Joint" },
                                  { AnatomyFaultKind::Ring, "Hang It as Guessed" } };

const Mending* MendingOf(const AnatomyProblem& problem)
{
    const auto found = std::ranges::find(kMendings, problem.Fault, &Mending::Of);
    return found != std::end(kMendings) ? &*found : nullptr;
}
} // namespace

std::string AnatomyPartProperties::Title() const
{
    const std::optional<std::size_t> part = Body.PickedPart();
    return part ? SentenceStart(SpokenPartName(Body.Reading().Body.Parts[*part].Name)) : std::string{};
}

std::uint64_t AnatomyPartProperties::Revision() const
{
    const std::optional<std::size_t> part = Body.PickedPart();
    return part ? std::hash<std::string>{}(Body.Reading().Body.Parts[*part].Name) + Body.PickedShape() : 0;
}

void AnatomyPartProperties::AppendProblem(std::size_t part, std::vector<PropertyNode>& nodes) const
{
    const AnatomyReading& reading = Body.Reading();
    const AnatomyProblem* problem = reading.ProblemOf(part);
    if (problem == nullptr)
        return;
    nodes.push_back(NoteProperty(std::string(kProblem), "Problem", problem->OnPart + "."));
    if (const Mending* mending = MendingOf(*problem))
        nodes.back().Descriptor.Verbs = { { .Id = "mend", .Label = mending->Label } };
    if (!problem->Past)
        return;
    nodes.back().Descriptor.Tooltip = "Show takes the stage to that clip, where the joint goes furthest.";
    nodes.back().Descriptor.Verbs = { { .Id = "show", .Label = "Show" } };
    const AnatomyJoint widest = AllowWhatClipsUse(Body.Character(), reading, part, Body.Sides).Parts[part].Joint;
    const AnatomyJoint& joint = reading.Body.Parts[part].Joint;
    const std::vector<std::string> widened =
        WideningTexts(joint, widest, LeanNamesOf(Body.Character().Bound[*reading.Bones[part]].Rotation, joint));
    const bool one = widened.size() == 1;
    if (!one)
        nodes.push_back(NoteProperty("widening", "Widening", SentenceStart(JoinText(widened, ", "))));
    nodes.push_back(NoteProperty(std::string(kWiden), "", ""));
    nodes.back().Descriptor.Tooltip = "Lets the joint go as far as its clips take it.";
    nodes.back().Descriptor.Verbs = {
        { .Id = std::string(kWiden), .Label = one ? "Allow " + widened.front() : "Widen the Limit" }
    };
}

std::vector<PropertyNode> AnatomyPartProperties::Nodes() const
{
    const std::optional<std::size_t> picked = Body.PickedPart();
    if (!picked)
        return {};
    const AnatomyReading& reading = Body.Reading();
    const std::size_t part = *picked;
    std::vector<PropertyNode> nodes;
    if (!Body.Editing.Error().empty())
        nodes.push_back(NoteProperty("error", "Not done", Body.Editing.Error()));
    AppendProblem(part, nodes);
    if (!reading.AsGuessed[part])
    {
        PropertyNode edited = NoteProperty(std::string(kEdited), "Edited by hand", "");
        edited.Descriptor.Tooltip = "The guess leaves this part as you made it. Going back puts there what the mesh "
                                    "suggests.";
        if (reading.Bones[part] && reading.Guess.PartOn(*reading.Bones[part]))
            edited.Descriptor.Verbs = { { .Id = "guess",
                                          .Label = Body.PartWithPicked() ? "Both Back to the Guess" : "Back to the Guess" } };
        nodes.push_back(std::move(edited));
    }
    nodes.push_back(NoteProperty("bone", "Bone", reading.Body.Parts[part].Bone));
    nodes.push_back(AnatomySidesProperty(Body));
    return nodes;
}

bool AnatomyPartProperties::BeginEdit(std::string_view)
{
    return Body.PickedPart().has_value();
}

PropertyEditResult AnatomyPartProperties::PreviewEdit(std::string_view, std::string_view)
{
    return Body.PickedPart() ? PropertyEditResult::Unchanged : PropertyEditResult::Gone;
}

PropertyEditResult AnatomyPartProperties::CommitEdit(std::string_view key, std::string_view value)
{
    const std::optional<std::size_t> part = Body.PickedPart();
    if (part && key == kAnatomyPartName)
        return Rename(*part, value);
    return part && key == kAnatomyMirror ? SetAnatomySides(Body, value) : PropertyEditResult::Gone;
}

PropertyEditResult AnatomyPartProperties::Act(std::string_view key, std::string_view, std::string_view)
{
    const std::optional<std::size_t> part = Body.PickedPart();
    const auto stepped = [&](const AnatomyData& after) {
        return Body.Editing.Step(after) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    };
    if (part && key == kWiden)
        return stepped(AllowWhatClipsUse(Body.Character(), Body.Reading(), *part, Body.Sides));
    if (part && key == kEdited)
        return stepped(UseGuessFor(Body.Character(), Body.Reading(), *part, Body.Sides));
    const AnatomyProblem* problem = part && key == kProblem ? Body.Reading().ProblemOf(*part) : nullptr;
    if (problem == nullptr)
        return PropertyEditResult::Gone;
    if (problem->Fault == AnatomyFaultKind::Joint)
        return stepped(GuessJointAgain(Body.Character(), Body.Reading(), *part));
    if (problem->Fault == AnatomyFaultKind::Ring)
        return stepped(HangAsGuessed(Body.Character(), Body.Reading(), *part));
    if (!problem->Past)
        return PropertyEditResult::Gone;
    Body.ShowMoment(Body.Character().Moments.When[problem->Past.At]);
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyPartProperties::Rename(std::size_t part, std::string_view name)
{
    const AnatomyData& body = Body.Reading().Body;
    const AnatomyCharacter& character = Body.Character();
    const std::string was = body.Parts[part].Name;
    const std::optional<std::size_t> across = OppositePart(body, character.Skeleton, character.Bound, part);
    std::string wanted = PartNameFrom(name);
    if (wanted.empty())
        return PropertyEditResult::Refused;
    if (across && OtherSideName(wanted) == wanted)
        wanted += IsOnTheLeft(character.Bound[*Body.Reading().Bones[part]].Position) ? "_l" : "_r";
    if (wanted == was)
        return PropertyEditResult::Unchanged;
    const bool both = across && Body.Sides == AnatomySides::Both;
    const std::string other = both ? body.Parts[*across].Name : std::string{};
    const bool renamed = Body.Editing.Write([&](AnatomyWriting& writing) {
        return writing.Rename(was, wanted) && (!both || writing.Rename(other, OtherSideName(wanted)));
    });
    if (!renamed)
        return PropertyEditResult::Refused;
    Body.Subject.Refresh();
    Body.Pick(PartNamed(Body.Reading().Body, wanted));
    return PropertyEditResult::Applied;
}
