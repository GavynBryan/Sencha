#include "rehearsal/RehearsalOverviewSection.h"

#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "replay/LogicReplayDesk.h"
#include "text/PathLeaf.h"

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace
{
constexpr std::string_view kBack = "back";
constexpr std::string_view kGoOn = "go_on";
} // namespace

std::vector<PropertyNode> RehearsalOverviewSection::Nodes() const
{
    std::vector<PropertyNode> nodes;
    if (Rehearsal == nullptr)
        return nodes;
    // The graph on show may be another, such as one that this one runs.
    nodes.push_back(NoteProperty("of", "Rehearses", std::string(PathLeaf(Rehearsal->Script().Graph))));
    nodes.push_back(NoteProperty("shows", "", "This shows in what order things happen, and what stops what. It does not "
                                              "show whether a fight feels right: nothing moves here, and nobody plays."));
    if (const std::string& problem = Rehearsal->Stage().Problem(); !problem.empty())
        nodes.push_back(NoteProperty("problem", "Problem", problem));
    else if (const std::optional<std::uint64_t> at = Replays.LookingBackAt())
    {
        PropertyNode back = NoteProperty(std::string(kBack), "Looking back",
                                         std::format("at {}. Going on from here undoes what came after.", SecondsText(*at)));
        back.Descriptor.Verbs = { { .Id = std::string(kGoOn), .Label = "Go On from Here" } };
        nodes.push_back(std::move(back));
    }
    else if (!Rehearsal->CanGoOn())
        nodes.push_back(NoteProperty("longest", "At its longest",
                                     std::format("A rehearsal goes no further than {}. Go back, or start over.",
                                                 SecondsText(kLongestRehearsal))));
    if (Rehearsal->Stage().Verbs().WantedToMakeMore())
        nodes.push_back(NoteProperty("made", "Made too many", std::format("Verbs answered with {} new entities, and now answer "
                                                                          "with nobody.", RehearsedVerbs::kMostMade)));
    return nodes;
}

PropertyEditResult RehearsalOverviewSection::Act(std::string_view key, std::string_view verb, std::string_view)
{
    return Rehearsal != nullptr && key == kBack && verb == kGoOn ? GoOnFromHere() : PropertyEditResult::Gone;
}

PropertyEditResult RehearsalOverviewSection::GoOnFromHere()
{
    const std::optional<std::uint64_t> at = Replays.LookingBackAt();
    if (!at)
        return PropertyEditResult::Gone;
    Rehearsal->GoBackTo(*at);
    // When that is the last tick already nothing is run again, and the replay would go on looking back.
    Replays.GoLive();
    return PropertyEditResult::Applied;
}
