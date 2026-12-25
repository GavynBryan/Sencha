#include "authoring/AnatomyBodyProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyWriting.h"
#include "authoring/AnimationPreviewWorkspace.h"

#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"

#include <algorithm>
#include <format>
#include <optional>

namespace
{
constexpr std::string_view kFineness = "fineness";
constexpr std::string_view kMirror = "mirror";
constexpr std::string_view kWeight = "weight";
constexpr std::string_view kProblem = "problem.";
constexpr std::size_t kMostProblemsSaid = 3;
// Kilograms.
constexpr double kLeastWeight = 0.1;
constexpr double kMostWeight = 1.0e6;

std::string GhostText(const AnatomyReading& reading)
{
    if (HoldsNoMoreParts(reading.Body))
        return std::format("{} parts is all a body can have.", reading.Body.Parts.size());
    if (reading.Ghosts.empty())
        return reading.Body.Parts.empty() ? "The character's mesh gives nothing to guess from. Click a limb to add a part."
                                          : "Every part is kept. Click one to change it.";
    return std::format("{} {} a guess from the mesh. Click one to keep it.", reading.Ghosts.size(),
                       reading.Ghosts.size() == 1 ? "is still a ghost:" : "are still ghosts:");
}

// Of the ghosts whose bones hang elsewhere than the guess has them; empty where the two agree.
std::string DisagreementText(const AnatomyReading& reading)
{
    for (const std::size_t ghost : reading.Ghosts)
        if (const AnatomyGuess& guess = reading.Guess.Parts[ghost]; guess.AgainstSkeleton)
            return std::format("The skeleton does not hang the {} from the {}. The guess does, since they touch.",
                               SpokenPartName(guess.Name),
                               SpokenPartName(reading.Guess.Parts[static_cast<std::size_t>(guess.HangsFrom)].Name));
    return {};
}
} // namespace

std::string AnatomyBodyProperties::Title() const
{
    const std::size_t parts = Body.Reading().Body.Parts.size();
    return parts == 0 ? "No body yet" : std::format("{} {}", parts, parts == 1 ? "part" : "parts");
}

std::vector<PropertyNode> AnatomyBodyProperties::Nodes() const
{
    if (!Body.Subject.Missing().empty())
        return { NoteProperty("missing", "Body", Body.Subject.Missing()) };
    const AnatomyReading& reading = Body.Reading();
    std::vector<PropertyNode> nodes;
    if (!Body.Subject.IsOnStage())
        nodes.push_back(NoteProperty("elsewhere", "Stage", "The character on the stage is not this rig's."));
    if (!Body.Editing.Error().empty())
        nodes.push_back(NoteProperty("error", "Problem", Body.Editing.Error()));

    PropertyNode ghosts = NoteProperty("ghosts", "Parts", GhostText(reading));
    if (!reading.Ghosts.empty() && !HoldsNoMoreParts(reading.Body))
        ghosts.Descriptor.Verbs = { { .Id = "keep", .Label = std::format("Keep all {}", reading.Ghosts.size()) } };
    nodes.push_back(std::move(ghosts));
    if (const std::string text = DisagreementText(reading); !text.empty())
        nodes.push_back(NoteProperty("disagrees", "The guess", text));
    const std::size_t said = std::min(reading.Problems.size(), kMostProblemsSaid);
    for (std::size_t problem = 0; problem < said; ++problem)
    {
        PropertyNode node = NoteProperty(std::format("{}{}", kProblem, problem), "Problem", reading.Problems[problem].Text);
        node.Descriptor.Verbs = { { .Id = "show", .Label = "Show" } };
        nodes.push_back(std::move(node));
    }
    if (const std::size_t more = reading.Problems.size() - said; more > 0)
        nodes.push_back(NoteProperty("problems", "", std::format("{} more, in red on the body.", more)));
    nodes.push_back(NumberProperty(std::string(kFineness), "Few to many", static_cast<double>(Body.Subject.Fineness()),
                                   0.0, static_cast<double>(kFinenessSteps.size() - 1), 1.0,
                                   "How finely the guess divides the body. Parts you have shaped stay as they are."));
    nodes.push_back(ToggleProperty(std::string(kMirror), "Mirror", Body.Sides == AnatomySides::Both,
                                   "What you do to one side happens to the other."));
    if (Body.Subject.Document() != nullptr)
        nodes.push_back(NumberProperty(std::string(kWeight), "Weight, kg", reading.Body.Mass, kLeastWeight, kMostWeight, 1.0,
                                       "Of the whole body, shared among its parts by their size."));
    return nodes;
}

bool AnatomyBodyProperties::BeginEdit(std::string_view key)
{
    if (key != kFineness)
        return key == kMirror || (key == kWeight && Body.Subject.Document() != nullptr);
    Divided = Body.Reading();
    return Body.Subject.Document() == nullptr || Body.Editing.Begin();
}

PropertyEditResult AnatomyBodyProperties::PreviewEdit(std::string_view key, std::string_view value)
{
    if (key != kFineness)
        return PropertyEditResult::Unchanged;
    const std::optional<double> step = ParseNumber(value, 0.0, static_cast<double>(kFinenessSteps.size() - 1));
    if (!step)
        return PropertyEditResult::Refused;
    const auto fineness = static_cast<std::size_t>(*step + 0.5);
    if (fineness == Body.Subject.Fineness())
        return PropertyEditResult::Unchanged;
    Body.Subject.SetFineness(fineness);
    Body.Editing.Preview(DivideAs(Body.Character(), Divided, fineness));
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyBodyProperties::CommitEdit(std::string_view key, std::string_view value)
{
    if (key == kMirror)
    {
        const std::optional<bool> on = ParseToggle(value);
        if (!on)
            return PropertyEditResult::Refused;
        Body.Sides = *on ? AnatomySides::Both : AnatomySides::One;
        return PropertyEditResult::Applied;
    }
    if (key == kWeight)
    {
        const std::optional<double> kilograms = ParseNumber(value, kLeastWeight, kMostWeight);
        const bool written = kilograms && Body.Editing.Write([&](AnatomyWriting& writing) {
            writing.SetMass(static_cast<float>(*kilograms));
            return true;
        });
        return written ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    }
    if (key != kFineness)
        return PropertyEditResult::Gone;
    if (PreviewEdit(key, value) == PropertyEditResult::Refused)
        return PropertyEditResult::Refused;
    if (Body.Editing.IsOpen())
        Body.Editing.Commit(DivideAs(Body.Character(), Divided, Body.Subject.Fineness()));
    return PropertyEditResult::Applied;
}

void AnatomyBodyProperties::CancelEdit(std::string_view key)
{
    if (key != kFineness)
        return;
    Body.Subject.SetFineness(Divided.Fineness);
    Body.Editing.Cancel();
}

PropertyEditResult AnatomyBodyProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    if (key == "ghosts" && verb == "keep")
    {
        const std::vector<std::size_t> ghosts = Body.Reading().Ghosts;
        Body.Keep(ghosts);
        return PropertyEditResult::Applied;
    }
    if (const std::optional<PropertyKeyIndex> problem = ParsePropertyKeyIndex(key, kProblem);
        problem && problem->Rest.empty() && problem->Index < Body.Reading().Problems.size() && verb == "show")
    {
        Body.Pick(Body.Reading().Problems[problem->Index].Part);
        return PropertyEditResult::Applied;
    }
    return PropertyEditResult::Gone;
}
