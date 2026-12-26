#include "authoring/AnatomyPartProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyMirror.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomySidesProperty.h"
#include "authoring/AnatomyWriting.h"

#include "properties/SettingProperties.h"
#include "text/SentenceStart.h"

#include <core/text/JoinText.h>

#include <format>
#include <functional>
#include <utility>

namespace
{
constexpr std::string_view kWiden = "widen";
constexpr std::string_view kEdited = "edited";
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
    nodes.push_back(NoteProperty("problem", "Problem", problem->OnPart + "."));
    if (!problem->PastLimit)
        return;
    const AnatomyJoint& joint = reading.Body.Parts[part].Joint;
    const std::vector<std::string> widened = WideningTexts(joint, WidenedTo(joint, reading.Used[part]));
    const bool one = widened.size() == 1;
    nodes.push_back(NoteProperty(std::string(kWiden), "", one ? std::string{} : SentenceStart(JoinText(widened, ", "))));
    nodes.back().Descriptor.Tooltip = "Lets the joint go as far as its clips take it.";
    nodes.back().Descriptor.Verbs = {
        { .Id = std::string(kWiden), .Label = one ? "Allow " + widened.front() : "Allow These" }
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
    AppendProblem(part, nodes);
    if (!reading.AsGuessed[part])
    {
        PropertyNode edited = NoteProperty(std::string(kEdited), "Edited", "By hand");
        edited.Descriptor.Tooltip = "The guess leaves this part as you made it. Discarding puts back what the mesh "
                                    "suggests.";
        if (reading.Bones[part] && reading.Guess.PartOn(*reading.Bones[part]))
            edited.Descriptor.Verbs = { { .Id = "guess", .Label = "Discard My Edits" } };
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
    if (part && key == kWiden)
        Body.Editing.Step(AllowWhatClipsUse(Body.Character(), Body.Reading(), *part, Body.Sides));
    else if (part && key == kEdited)
        Body.Editing.Step(UseGuessFor(Body.Character(), Body.Reading(), *part, Body.Sides));
    else
        return PropertyEditResult::Gone;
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
