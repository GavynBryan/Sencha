#include "authoring/AnatomyBodyProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyRoom.h"
#include "authoring/AnatomySidesProperty.h"
#include "authoring/AnatomyWriting.h"

#include "properties/SettingProperties.h"

#include <cmath>
#include <format>
#include <optional>

namespace
{
constexpr std::string_view kFineness = "fineness";
constexpr std::string_view kWeight = "weight";
constexpr std::string_view kGhosts = "ghosts";
// Kilograms.
constexpr double kLeastWeight = 0.1;
constexpr double kMostWeight = 1.0e6;

std::string GhostText(const AnatomyReading& reading, const AnatomyKeeping& all)
{
    const std::size_t ghosts = reading.Ghosts.size();
    if (ghosts == 0)
        return !reading.Body.Parts.empty() ? "Every part is kept. Click one to change it."
                                           : "The mesh gives nothing to guess from. Click a limb to add a part.";
    if (!all.HasRoom)
        return std::format("{} {}. {}", ghosts, ghosts == 1 ? "is still a ghost" : "are still ghosts",
                           WhyNoRoomForParts(reading.Body, all.Added()));
    return std::format("{} {} guessed from the mesh. Click one to keep it.", ghosts,
                       ghosts == 1 ? "is still a ghost," : "are still ghosts,");
}

// Of the ghosts whose bones hang elsewhere than the guess has them; empty where the two agree.
std::string DisagreementText(const AnatomyReading& reading)
{
    std::vector<std::string> names;
    for (const std::size_t ghost : reading.Ghosts)
        if (reading.Guess.Parts[ghost].AgainstSkeleton)
            names.push_back(reading.Guess.Parts[ghost].Name);
    if (names.empty())
        return {};
    return std::format("The skeleton has the {} hanging elsewhere, so the guess goes by what {}. Nothing to do.",
                       SpokenPartNames(names), names.size() == 1 ? "it touches" : "they touch");
}

double PartsAt(const AnatomyCharacter& character, std::size_t fineness)
{
    return static_cast<double>(character.Fits[fineness].Parts.size());
}

// The fineness whose number of parts is nearest to this one, and of those as near the one there is now.
std::size_t FinenessGiving(const AnatomyCharacter& character, double parts, std::size_t now)
{
    std::size_t nearest = now;
    for (std::size_t fineness = 0; fineness < character.Fits.size(); ++fineness)
        if (std::abs(PartsAt(character, fineness) - parts) < std::abs(PartsAt(character, nearest) - parts))
            nearest = fineness;
    return nearest;
}
} // namespace

std::string AnatomyBodyProperties::Title() const
{
    const std::size_t parts = Body.Reading().Body.Parts.size();
    return parts == 0 ? "No body yet" : std::format("Body of {} {}", parts, parts == 1 ? "part" : "parts");
}

std::vector<PropertyNode> AnatomyBodyProperties::Nodes() const
{
    if (!Body.Subject.Missing().empty())
        return { NoteProperty("missing", "Body", Body.Subject.Missing()) };
    std::vector<PropertyNode> nodes;
    if (!Body.Subject.IsOnStage())
        nodes.push_back(NoteProperty("elsewhere", "Stage", "The character on the stage is not this rig's."));
    if (!Body.Editing.Error().empty())
        nodes.push_back(NoteProperty("error", "Problem", Body.Editing.Error()));

    const AnatomyKeeping& all = Body.OfferOfEveryGhost();
    PropertyNode ghosts = NoteProperty(std::string(kGhosts), "Parts", GhostText(Body.Reading(), all));
    if (all.HasRoom && all.Added() > 0)
        ghosts.Descriptor.Verbs = { { .Id = "keep", .Label = std::format("Keep All {}", all.Added()) } };
    nodes.push_back(std::move(ghosts));
    if (const std::string text = DisagreementText(Body.Reading()); !text.empty())
        nodes.push_back(NoteProperty("disagrees", "", text));
    AppendSettings(nodes);
    return nodes;
}

void AnatomyBodyProperties::AppendSettings(std::vector<PropertyNode>& nodes) const
{
    const AnatomyCharacter& character = Body.Character();
    nodes.push_back(NumberProperty(std::string(kFineness), "Parts in the guess",
                                   PartsAt(character, Body.Subject.Fineness()), PartsAt(character, 0),
                                   PartsAt(character, character.Fits.size() - 1), 1.0,
                                   "Drag for fewer or more. Parts you have edited stay as they are."));
    nodes.push_back(AnatomySidesProperty(Body));
    if (Body.Subject.Document() != nullptr)
        nodes.push_back(NumberProperty(std::string(kWeight), "Weight, kg", Body.Reading().Body.Mass, kLeastWeight,
                                       kMostWeight, 1.0,
                                       "Of the whole body, shared among its parts by their size."));
}

bool AnatomyBodyProperties::BeginEdit(std::string_view key)
{
    if (key != kFineness)
        return key == kAnatomyMirror || (key == kWeight && Body.Subject.Document() != nullptr);
    Divided = Body.Reading();
    return Body.Subject.Document() == nullptr || Body.Editing.Begin();
}

PropertyEditResult AnatomyBodyProperties::PreviewEdit(std::string_view key, std::string_view value)
{
    if (key != kFineness)
        return PropertyEditResult::Unchanged;
    const std::optional<double> parts = ParseNumber(value);
    if (!parts)
        return PropertyEditResult::Refused;
    const std::size_t fineness = FinenessGiving(Body.Character(), *parts, Body.Subject.Fineness());
    if (fineness == Body.Subject.Fineness())
        return PropertyEditResult::Unchanged;
    Body.Subject.SetFineness(fineness);
    Body.Editing.Preview(DivideAs(Body.Character(), Divided, fineness));
    return PropertyEditResult::Applied;
}

PropertyEditResult AnatomyBodyProperties::CommitEdit(std::string_view key, std::string_view value)
{
    if (key == kAnatomyMirror)
        return SetAnatomySides(Body, value);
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

PropertyEditResult AnatomyBodyProperties::Act(std::string_view key, std::string_view, std::string_view)
{
    if (key != kGhosts)
        return PropertyEditResult::Gone;
    return Body.Keep(Body.OfferOfEveryGhost()) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
}
