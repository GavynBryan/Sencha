#include "rehearsal/RehearsalProgressSection.h"

#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "replay/LogicReplayDesk.h"

#include <format>
#include <optional>
#include <string>
#include <utility>

namespace
{
constexpr std::string_view kDone = "done.";
constexpr std::string_view kUndo = "undo";
} // namespace

std::vector<PropertyNode> RehearsalProgressSection::Nodes() const
{
    std::vector<PropertyNode> nodes;
    if (Rehearsal == nullptr)
        return nodes;
    if (Rehearsal->Stage().Problem().empty() && !Replays.LookingBackAt())
        nodes.push_back(WaitsRow());
    nodes.push_back(DoneRow());
    return nodes;
}

PropertyNode RehearsalProgressSection::WaitsRow() const
{
    PropertyNode waits = GroupProperty("waits", "Waits for");
    for (std::string& line : Rehearsal->Stage().Waits())
        waits.Children.push_back(NoteProperty(std::format("waits.{}", waits.Children.size()), "", std::move(line)));
    if (waits.Children.empty())
        waits.Children.push_back(NoteProperty("waits.nothing", "", "Nothing"));
    return waits;
}

PropertyNode RehearsalProgressSection::DoneRow() const
{
    PropertyNode done = GroupProperty("done", "What you did");
    const PlayRecordingReader& recording = Rehearsal->Stage().Recording();
    // The recording has one for each act that was done, in their order.
    for (const PlayRecord& record : recording.Records())
    {
        if (recording.Lanes()[record.Lane].Kind != kRehearsalLane)
            continue;
        PropertyNode row =
            NoteProperty(std::format("{}{}", kDone, done.Children.size()), SecondsText(record.Tick), record.Says);
        row.Descriptor.Verbs = { { .Id = std::string(kUndo), .Label = "Undo", .Removes = true } };
        done.Children.push_back(std::move(row));
    }
    if (done.Children.empty())
        done.Children.push_back(NoteProperty("done.nothing", "", "Nothing yet"));
    return done;
}

PropertyEditResult RehearsalProgressSection::Act(std::string_view key, std::string_view verb, std::string_view)
{
    const std::optional<PropertyKeyIndex> done = ParsePropertyKeyIndex(key, kDone);
    if (Rehearsal == nullptr || verb != kUndo || !done || done->Index >= Rehearsal->Script().Acts.size())
        return PropertyEditResult::Gone;
    Rehearsal->Undo(done->Index);
    return PropertyEditResult::Applied;
}
