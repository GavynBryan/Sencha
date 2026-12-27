#include "replay/LogicReplayProperties.h"

#include "LogicWorkbench.h"
#include "map/LogicMapKeys.h"
#include "properties/SettingProperties.h"
#include "replay/LogicReplay.h"
#include "text/NumberAfter.h"

#include <algorithm>
#include <format>
#include <functional>
#include <ranges>
#include <string>

namespace
{
constexpr std::size_t kMostShown = 12;
constexpr std::string_view kDid = "did.";

// Itself, one of its wires, or something inside it.
bool IsOfPart(std::string_view key, std::string_view part)
{
    return key.starts_with(part) && (key.size() == part.size() || key[part.size()] == '#' || key[part.size()] == '.');
}

std::size_t CountGone(const LogicPlayback& played, const JsonValue& data)
{
    return static_cast<std::size_t>(std::ranges::count_if(played.Parts(), [&](const LogicPartPlayed& part) {
        return part.Key.find('#') == std::string::npos && !ParseLogicMapKey(data, part.Key);
    }));
}
} // namespace

std::vector<PropertyNode> LogicReplayProperties::Nodes() const
{
    std::vector<PropertyNode> nodes;
    if (!Replay.IsOpen())
        return nodes;
    const PlayRecordingReader& recording = Replay.Recording();
    if (!Replay.File().empty())
        nodes.push_back(NoteProperty("file", "File", Replay.File().filename().string()));
    if (!Replay.Lane())
    {
        nodes.push_back(NoteProperty("lane", "Ran", "This graph is not in the recording."));
        AppendWhatIsMissing(nodes);
        return nodes;
    }
    const PlayLane& lane = recording.Lanes()[*Replay.Lane()];
    nodes.push_back(NoteProperty("lane", "Ran on", lane.Label.empty() ? lane.Entity
                                                                      : std::format("{}, for {}", lane.Entity, lane.Label)));
    AppendWhatIsMissing(nodes);
    PropertyNode did = GroupProperty("did", "What it did, latest first");
    for (const std::size_t record : LatestOfSelected())
    {
        PropertyNode one = NoteProperty(std::format("{}{}", kDid, record),
                                        std::format("{:.2f} s", Replay.SecondsOf(recording.Records()[record].Tick)),
                                        DescribePlayRecord(recording.Records()[record]));
        one.Descriptor.Verbs = { { .Id = "go", .Label = "Go There" } };
        did.Children.push_back(std::move(one));
    }
    if (did.Children.empty())
        did.Children.push_back(NoteProperty("did.nothing", "", "Nothing yet"));
    nodes.push_back(std::move(did));
    return nodes;
}

void LogicReplayProperties::AppendWhatIsMissing(std::vector<PropertyNode>& nodes) const
{
    const PlayRecordingReader& recording = Replay.Recording();
    // Only of one written over the one that was opened.
    if (!recording.Problem().empty())
        nodes.push_back(NoteProperty("problem", "Problem", recording.Problem()));
    if (recording.Lost() > 0)
        nodes.push_back(NoteProperty("lost", "Lost", std::format("{} things happened that it does not hold: before "
                                                                 "it began, or more at once than the game keeps",
                                                                 recording.Lost())));
    if (recording.NotUnderstood() > 0)
        nodes.push_back(NoteProperty("not_understood", "Not understood",
                                     std::format("{} lines say nothing this editor knows", recording.NotUnderstood())));
    if (!recording.CutShort().empty())
        nodes.push_back(NoteProperty("cut_short", "Stopped early", recording.CutShort()));
    const JsonValue* data = Workbench.Data();
    if (const std::size_t gone = Replay.Lane() && data != nullptr ? CountGone(Replay.Playback(), *data) : 0; gone > 0)
        nodes.push_back(NoteProperty("gone", "Changed since",
                                     std::format("{} parts of the graph that did something in it are not there now", gone)));
}

std::vector<std::size_t> LogicReplayProperties::LatestOfSelected() const
{
    const LogicPlayback& played = Replay.Playback();
    const std::vector<std::string>& selected = Workbench.Selected();
    std::string part = selected.size() == 1 ? selected.front() : std::string();
    if (const std::optional<std::size_t> state = Workbench.Inside(); part.empty() && state)
        part = LogicMapKey(*Workbench.Data(), { .List = "states", .Index = *state });

    std::vector<std::size_t> latest;
    const auto takeLast = [&](const auto& places, std::size_t count) {
        for (std::size_t i = count; i-- > 0 && count - i <= kMostShown;)
            latest.push_back(places[i]);
    };
    if (part.empty())
        takeLast(std::views::iota(std::size_t{ 0 }), played.HappenedByNow());
    for (std::size_t place = 0; !part.empty() && place < played.Parts().size(); ++place)
        if (const std::vector<std::size_t>& about = played.HappenedTo(place); IsOfPart(played.Parts()[place].Key, part))
            takeLast(about, static_cast<std::size_t>(std::ranges::lower_bound(about, played.HappenedByNow()) - about.begin()));
    std::ranges::sort(latest, std::greater{});
    latest.erase(std::ranges::unique(latest).begin(), latest.end());
    latest.resize(std::min(latest.size(), kMostShown));
    std::ranges::transform(latest, latest.begin(), [&](std::size_t i) { return played.Happenings()[i].Record; });
    return latest;
}

PropertyEditResult LogicReplayProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    const std::optional<std::uint64_t> record = NumberAfter(key, kDid);
    if (!Replay.IsOpen() || verb != "go" || !record || *record >= Replay.Recording().Records().size())
        return PropertyEditResult::Gone;
    GoTo(Replay.Recording().Records()[*record].Tick);
    return PropertyEditResult::Applied;
}
