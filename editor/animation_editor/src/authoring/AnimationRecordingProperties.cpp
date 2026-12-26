#include "authoring/AnimationRecordingProperties.h"

#include "properties/SettingProperties.h"

#include <anim/AnimDecisionRecording.h>

#include <algorithm>
#include <format>
#include <map>
#include <string_view>

namespace
{
// Shown at once; a filter narrows the rest.
constexpr std::size_t kRowsShown = 200;


std::vector<std::uint32_t> RigLanesOf(const PlayRecordingReader& recording)
{
    std::vector<std::uint32_t> lanes;
    for (std::uint32_t lane = 0; lane < recording.Lanes().size(); ++lane)
        if (recording.Lanes()[lane].Kind == kAnimRigLane)
            lanes.push_back(lane);
    return lanes;
}

// One for each of `rigs`. An entity that came back has the name it had, so those of the same name are numbered.
std::vector<std::string> RigTitles(const PlayRecordingReader& recording, const std::vector<std::uint32_t>& rigs)
{
    std::vector<std::string> titles;
    std::map<std::string, int> named;
    for (const std::uint32_t rig : rigs)
    {
        const PlayLane& lane = recording.Lanes()[rig];
        const std::string title = std::format("{}, {}", lane.Entity, lane.Asset.empty() ? "no rig bound" : lane.Asset);
        const int number = ++named[title];
        titles.push_back(number == 1 ? title : std::format("{} ({})", title, number));
    }
    return titles;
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
    const std::vector<std::uint32_t> rigs = RigLanesOf(recording);
    const std::vector<std::string> titles = RigTitles(recording, rigs);
    const std::size_t shown = static_cast<std::size_t>(std::ranges::find(rigs, *Shown) - rigs.begin());
    PropertyNode rig =
        OpenChoiceProperty("rig", "Rig", { titles.begin(), titles.end() }, titles[shown], "Whose decisions are shown");
    if (!recording.Lanes()[*Shown].Asset.empty())
        rig.Descriptor.Verbs = { { .Id = "open", .Label = "Open Its Rig" } };
    nodes.push_back(std::move(rig));
    if (recording.Lost() > 0)
        nodes.push_back(NoteProperty("lost", "Lost",
                                     std::format("{} things that happened were overwritten before they were recorded.",
                                                 recording.Lost())));
    if (!recording.CutShort().empty())
        nodes.push_back(NoteProperty("cut_short", "Stopped early", recording.CutShort()));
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
    while (Recording.ReadOn() != PlayRecordingFile::Added::Nothing)
    {
    }
    const std::vector<std::uint32_t> lanes = RigLanesOf(Recording.Recording());
    Error = Recording.Recording().Problem();
    if (Error.empty() && lanes.empty())
        Error = "It holds no rig: tell anim.trace which entity to follow, then record.";
    else if (Error.empty())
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
        const std::vector<std::uint32_t> rigs = RigLanesOf(Recording.Recording());
        const std::vector<std::string> titles = RigTitles(Recording.Recording(), rigs);
        if (const auto named = std::ranges::find(titles, value); named != titles.end())
            Shown = rigs[static_cast<std::size_t>(named - titles.begin())];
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
