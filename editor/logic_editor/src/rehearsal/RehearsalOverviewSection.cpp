#include "rehearsal/RehearsalOverviewSection.h"

#include "json/JsonObjectEdit.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "replay/LogicReplayDesk.h"
#include "text/PathLeaf.h"
#include "vocabulary/AuthoredSettingRows.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace
{
constexpr std::string_view kBack = "back";
constexpr std::string_view kGoOn = "go_on";
constexpr std::string_view kDone = "done.";
constexpr std::string_view kUndo = "undo";
constexpr std::string_view kStandIns = "stand_ins.";
constexpr std::string_view kComponents = "components.";
constexpr std::string_view kOwnComponents = "own_components";
constexpr std::string_view kSettings = "settings";

std::string SecondsText(const LogicRehearsal& rehearsal, std::uint64_t tick)
{
    return std::format("{:.2f} s", static_cast<double>(tick) * rehearsal.Stage().Recording().TickSeconds());
}
} // namespace

std::vector<PropertyNode> RehearsalOverviewSection::Nodes() const
{
    std::vector<PropertyNode> nodes;
    if (Rehearsal == nullptr)
        return nodes;
    nodes.push_back(NoteProperty("shows", "", "This shows in what order things happen, and what stops what. It does not "
                                              "show whether a fight feels right: nothing moves here, and nobody plays."));
    // The graph on show may be another, such as one that this one runs.
    nodes.push_back(NoteProperty("of", "Rehearses", std::string(PathLeaf(Rehearsal->Script().Graph))));
    AppendWhereItStands(nodes);
    if (Rehearsal->Stage().Verbs().WantedToMakeMore())
        nodes.push_back(NoteProperty("made", "Made too many", std::format("Verbs answered with {} new entities, and now answer "
                                                                          "with nobody.", RehearsedVerbs::kMostMade)));
    nodes.push_back(DoneRow());
    const LogicGraphDesc* graph = Rehearsal->Stage().Graph();
    if (graph == nullptr)
        return nodes;
    nodes.push_back(StandInsRow());
    // A setting whose parameter is gone keeps the graph from running until it is emptied here.
    if (const JsonValue& settings = Rehearsal->Script().Settings;
        !graph->Parameters.empty() || !JsonElementsOf(&settings).empty())
        nodes.push_back(AuthoredSettingsRow(std::string(kSettings), "Settings", "What a level would set on this graph.",
                                            graph->Parameters, &Rehearsal->Script().Settings));
    return nodes;
}

void RehearsalOverviewSection::AppendWhereItStands(std::vector<PropertyNode>& nodes) const
{
    LogicRehearsal& rehearsal = *Rehearsal;
    if (const std::string& problem = rehearsal.Stage().Problem(); !problem.empty())
    {
        nodes.push_back(NoteProperty("problem", "Problem", problem));
        return;
    }
    if (const std::optional<std::uint64_t> at = Replays.LookingBackAt())
    {
        PropertyNode back = NoteProperty(std::string(kBack), "Looking back",
                                         std::format("at {}. Going on from here undoes what came after.", SecondsText(rehearsal, *at)));
        back.Descriptor.Verbs = { { .Id = std::string(kGoOn), .Label = "Go On from Here" } };
        nodes.push_back(std::move(back));
        return;
    }
    if (!rehearsal.CanGoOn())
        nodes.push_back(NoteProperty("longest", "At its longest",
                                     std::format("A rehearsal goes no further than {}. Go back, or start over.",
                                                 SecondsText(rehearsal, kLongestRehearsal))));
    PropertyNode waits = GroupProperty("waits", "Waits for");
    for (std::string& line : rehearsal.Stage().Waits())
        waits.Children.push_back(NoteProperty(std::format("waits.{}", waits.Children.size()), "", std::move(line)));
    if (waits.Children.empty())
        waits.Children.push_back(NoteProperty("waits.nothing", "", "Nothing"));
    nodes.push_back(std::move(waits));
}

PropertyNode RehearsalOverviewSection::DoneRow() const
{
    PropertyNode done = GroupProperty("done", "What you did");
    const PlayRecordingReader& recording = Rehearsal->Stage().Recording();
    // The recording has one for each act that was done, in their order.
    for (const PlayRecord& record : recording.Records())
    {
        if (recording.Lanes()[record.Lane].Kind != kRehearsalLane)
            continue;
        PropertyNode row =
            NoteProperty(std::format("{}{}", kDone, done.Children.size()), SecondsText(*Rehearsal, record.Tick), record.Says);
        row.Descriptor.Verbs = { { .Id = std::string(kUndo), .Label = "Undo", .Removes = true } };
        done.Children.push_back(std::move(row));
    }
    if (done.Children.empty())
        done.Children.push_back(NoteProperty("done.nothing", "", "Nothing yet"));
    return done;
}

PropertyNode RehearsalOverviewSection::StandInsRow() const
{
    PropertyNode row = GroupProperty("stand_ins", "What stands in for its slots");
    const RehearsalScript& script = Rehearsal->Script();
    const auto componentsRow = [](std::string key, std::string_view label, const std::vector<std::string>& components) {
        std::string names;
        for (const std::string& name : components)
            names += std::format("{}{}", names.empty() ? "" : ", ", name);
        return TextProperty(std::move(key), std::format("{} also has", label), std::move(names),
                            "Components, by their identities, for what the graph asks of who has them.");
    };
    row.Children.push_back(componentsRow(std::string(kOwnComponents), kRehearsedSelf, script.OwnComponents));
    for (const LogicSlot& slot : Rehearsal->Stage().Graph()->Slots)
    {
        const std::string& label = slot.Label.empty() ? slot.Key : slot.Label;
        row.Children.push_back(NumberProperty(std::format("{}{}", kStandIns, slot.Key), label,
                                              RehearsedCountOf(slot, script), slot.Optional ? 0 : 1,
                                              slot.Most.value_or(1), 1, "How many entities it is given."));
        const auto given = script.Components.find(slot.Key);
        row.Children.push_back(componentsRow(std::format("{}{}", kComponents, slot.Key), label,
                                             given != script.Components.end() ? given->second : std::vector<std::string>()));
    }
    return row;
}

PropertyEditResult RehearsalOverviewSection::CommitEdit(std::string_view key, std::string_view value)
{
    const LogicGraphDesc* graph = Rehearsal != nullptr ? Rehearsal->Stage().Graph() : nullptr;
    if (graph == nullptr)
        return PropertyEditResult::Gone;
    if (key.starts_with(kStandIns))
    {
        const std::optional<double> count = ParseNumber(value);
        if (!count || *count < 0.0 || *count > kEntitySlotMost)
            return PropertyEditResult::Refused;
        Rehearsal->SetCount(std::string(key.substr(kStandIns.size())), static_cast<std::uint32_t>(*count));
        return PropertyEditResult::Applied;
    }
    if (key == kOwnComponents || key.starts_with(kComponents))
        return SetComponents(key, value);
    if (!key.starts_with(kSettings) || key.size() <= kSettings.size() + 1)
        return PropertyEditResult::Gone;
    std::optional<JsonValue> settings = EditedAuthoredSettings(graph->Parameters, &Rehearsal->Script().Settings,
                                                               key.substr(kSettings.size() + 1), value);
    if (!settings)
        return PropertyEditResult::Refused;
    Rehearsal->SetSettings(std::move(*settings));
    return PropertyEditResult::Applied;
}

PropertyEditResult RehearsalOverviewSection::Act(std::string_view key, std::string_view verb, std::string_view)
{
    if (Rehearsal == nullptr)
        return PropertyEditResult::Gone;
    if (key == kBack && verb == kGoOn)
        return GoOnFromHere();
    const std::optional<PropertyKeyIndex> done = ParsePropertyKeyIndex(key, kDone);
    if (verb != kUndo || !done || done->Index >= Rehearsal->Script().Acts.size())
        return PropertyEditResult::Gone;
    Rehearsal->Undo(done->Index);
    return PropertyEditResult::Applied;
}

PropertyEditResult RehearsalOverviewSection::SetComponents(std::string_view key, std::string_view names)
{
    std::vector<std::string> components;
    for (const JsonValue& name : JsonNamesFromText(names).AsArray())
        components.push_back(name.AsString());
    if (!std::ranges::all_of(components, [&](const std::string& name) { return Rehearsal->Stage().StandIns().CanGive(name); }))
        return PropertyEditResult::Refused;
    if (key == kOwnComponents)
        Rehearsal->SetOwnComponents(std::move(components));
    else
        Rehearsal->SetComponents(std::string(key.substr(kComponents.size())), std::move(components));
    return PropertyEditResult::Applied;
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
