#include "authoring/AnimationRecordingProperties.h"

#include "properties/SettingProperties.h"

#include <anim/AnimDecisionRecording.h>

#include <algorithm>
#include <format>
#include <string_view>

namespace
{
// Shown at once; a filter narrows the rest.
constexpr std::size_t kRowsShown = 200;

std::string RigTitle(const PlayLane& lane)
{
    return std::format("{}, {}", lane.Entity, lane.Asset.empty() ? "no rig bound" : lane.Asset);
}

std::vector<std::uint32_t> RigLanesOf(const PlayRecordingReader& recording)
{
    std::vector<std::uint32_t> lanes;
    for (std::uint32_t lane = 0; lane < recording.Lanes().size(); ++lane)
        if (recording.Lanes()[lane].Kind == kAnimRigLane)
            lanes.push_back(lane);
    return lanes;
}

bool Says(const PlayRecord& record, const std::string& filter)
{
    return record.Did.find(filter) != std::string::npos
        || DescribePlayRecord(record).find(filter) != std::string::npos;
}
} // namespace

std::vector<PropertyNode> AnimationRecordingProperties::Nodes() const
{
    PropertyNode file = TextProperty("file", "Recording", File,
                                     "A recording of play, made with recording.start or recording.save. It holds the "
                                     "rigs that anim.trace was told to follow.");
    file.Descriptor.Verbs = { { .Id = "read", .Label = "Read Recording" } };
    std::vector<PropertyNode> nodes{ std::move(file) };
    if (!Error.empty())
        nodes.push_back(NoteProperty("error", "Problem", Error));
    if (!Shown)
        return nodes;

    const PlayRecordingReader& recording = Recording.Recording();
    std::vector<std::string> titles;
    for (const std::uint32_t lane : RigLanesOf(recording))
        titles.push_back(RigTitle(recording.Lanes()[lane]));
    PropertyNode rig = OpenChoiceProperty("rig", "Rig", { titles.begin(), titles.end() },
                                          RigTitle(recording.Lanes()[*Shown]), "Whose decisions are shown");
    if (!recording.Lanes()[*Shown].Asset.empty())
        rig.Descriptor.Verbs = { { .Id = "open", .Label = "Open Its Rig" } };
    nodes.push_back(std::move(rig));
    if (recording.Lost() > 0)
        nodes.push_back(NoteProperty("lost", "Lost",
                                     std::format("{} things that happened were overwritten before they were recorded.",
                                                 recording.Lost())));
    nodes.push_back(TextProperty("filter", "Filter", Filter, "By what a decision says"));
    nodes.push_back(DecisionsNode(*Shown));
    return nodes;
}

PropertyNode AnimationRecordingProperties::DecisionsNode(std::uint32_t lane) const
{
    PropertyNode rows = GroupProperty("rows", "Decisions");
    std::size_t matched = 0;
    for (const PlayRecord& record : Recording.Recording().Records())
        if (record.Lane == lane && Says(record, Filter) && matched++ < kRowsShown)
            rows.Children.push_back(NoteProperty(std::format("rows.{}", rows.Children.size()),
                                                 std::format("{} {}", record.Tick, record.Did),
                                                 DescribePlayRecord(record)));
    rows.Descriptor.Label = matched > kRowsShown ? std::format("Decisions, the first {} of {}", kRowsShown, matched)
                                                 : std::format("Decisions, {}", matched);
    return rows;
}

bool AnimationRecordingProperties::Read()
{
    Shown.reset();
    Error.clear();
    if (!Recording.Open(File, Error))
        return false;
    while (Recording.ReadOn())
    {
    }
    const std::vector<std::uint32_t> lanes = RigLanesOf(Recording.Recording());
    if (lanes.empty())
        Error = "It holds no rig: tell anim.trace which entity to follow, then record.";
    else
        Shown = lanes.front();
    return Shown.has_value();
}

PropertyEditResult AnimationRecordingProperties::CommitEdit(std::string_view key, std::string_view value)
{
    if (key == "file")
        File = value;
    else if (key == "filter")
        Filter = value;
    else if (key == "rig" && Shown)
    {
        const std::vector<PlayLane>& lanes = Recording.Recording().Lanes();
        for (const std::uint32_t lane : RigLanesOf(Recording.Recording()))
            if (RigTitle(lanes[lane]) == value)
                Shown = lane;
    }
    else
        return PropertyEditResult::Gone;
    return PropertyEditResult::Applied;
}

PropertyEditResult AnimationRecordingProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    if (key == "file" && verb == "read")
        return Read() ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    if (key == "rig" && verb == "open" && Shown)
    {
        OpenRig(Recording.Recording().Lanes()[*Shown].Asset);
        return PropertyEditResult::Applied;
    }
    return PropertyEditResult::Gone;
}
