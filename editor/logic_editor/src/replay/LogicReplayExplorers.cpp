#include "replay/LogicReplayExplorers.h"

#include "replay/LogicReplay.h"
#include "text/PathLeaf.h"
#include "text/TextFilterMatch.h"

#include <logic/graph/LogicGraphRecording.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <system_error>
#include <utility>

namespace
{
constexpr std::string_view kFile = "file:";
constexpr std::string_view kLane = "lane:";

struct FoundRecording
{
    std::filesystem::file_time_type Written;
    std::filesystem::path File;
};

std::vector<FoundRecording> RecordingsIn(const std::filesystem::path& folder)
{
    std::vector<FoundRecording> found;
    std::error_code failure;
    for (std::filesystem::directory_iterator entry(folder, failure), end; !failure && entry != end;
         entry.increment(failure))
    {
        std::error_code unreadable;
        if (entry->path().extension() == kPlayRecordingExtension && entry->is_regular_file(unreadable))
            found.push_back({ entry->last_write_time(unreadable), entry->path() });
    }
    std::ranges::sort(found, [](const FoundRecording& a, const FoundRecording& b) {
        return a.Written != b.Written ? a.Written > b.Written : a.File > b.File;
    });
    return found;
}

std::string LaneTitle(const PlayLane& lane)
{
    const std::string_view ran = PathLeaf(lane.Asset);
    return lane.Label.empty() ? std::string(ran) : std::format("{} ({})", ran, lane.Label);
}

void AppendLanes(const LogicReplay& replay, std::optional<std::uint32_t> within, int depth,
                 std::vector<OutlineNode>& nodes)
{
    const std::vector<PlayLane>& lanes = replay.Recording().Lanes();
    // One is only ever within an earlier one.
    for (std::uint32_t lane = within ? *within + 1 : 0; lane < lanes.size(); ++lane)
    {
        if (lanes[lane].Kind != kLogicGraphLane || lanes[lane].Within != within)
            continue;
        nodes.push_back({ .Key = std::format("{}{}", kLane, lane), .Label = LaneTitle(lanes[lane]), .Depth = depth,
                          .Current = replay.Lane() == lane, .Note = std::format("on {}", lanes[lane].Entity) });
        AppendLanes(replay, lane, depth + 1, nodes);
    }
}

std::optional<std::uint64_t> NumberAfter(std::string_view key, std::string_view prefix)
{
    std::uint64_t number = 0;
    if (!key.starts_with(prefix)
        || std::from_chars(key.data() + prefix.size(), key.data() + key.size(), number).ec != std::errc{})
        return std::nullopt;
    return number;
}
} // namespace

std::vector<OutlineNode> LogicRecordingNodes(const std::filesystem::path& folder, const LogicReplay& replay)
{
    std::vector<std::filesystem::path> files;
    for (FoundRecording& found : RecordingsIn(folder))
        files.push_back(std::move(found.File));
    const std::filesystem::path& open = replay.Source().File();
    if (replay.IsOpen() && std::ranges::find(files, open) == files.end())
        files.insert(files.begin(), open);

    std::vector<OutlineNode> nodes;
    for (const std::filesystem::path& file : files)
    {
        const bool isOpen = replay.IsOpen() && file == open;
        nodes.push_back({ .Key = std::format("{}{}", kFile, file.string()), .Label = file.stem().string(),
                          .Current = isOpen && !replay.Lane() });
        if (isOpen)
            AppendLanes(replay, std::nullopt, 1, nodes);
    }
    return nodes;
}

LogicRecordingChosen LogicRecordingOfNode(std::string_view key)
{
    if (key.starts_with(kFile))
        return { .File = std::string(key.substr(kFile.size())), .Lane = std::nullopt };
    const std::optional<std::uint64_t> lane = NumberAfter(key, kLane);
    return { .File = {}, .Lane = lane ? std::optional(static_cast<std::uint32_t>(*lane)) : std::nullopt };
}

std::optional<std::filesystem::path> LatestRecordingIn(const std::filesystem::path& folder)
{
    const std::vector<FoundRecording> found = RecordingsIn(folder);
    return !found.empty() ? std::optional(found.front().File) : std::nullopt;
}

ExplorerPage LogicHappenedList::Explore(const LogicReplay& replay, const ExplorerQuery& query)
{
    const std::vector<PlayRecord>& records = replay.Recording().Records();
    if (Of != replay.Source().File() || Filter != query.Filter || records.size() < Looked)
        *this = {};
    Of = replay.Source().File();
    Filter = query.Filter;
    const auto titleOf = [&](const PlayRecord& record) {
        return std::format("{:.2f} s  {}", replay.SecondsOf(record.Tick), DescribePlayRecord(record));
    };
    const auto ranBy = [&](const PlayRecord& record) {
        const PlayLane& lane = replay.Recording().Lanes()[record.Lane];
        return std::format("{} on {}", LaneTitle(lane), lane.Entity);
    };
    for (; Looked < records.size(); ++Looked)
        if (Filter.empty() || TextFilterMatch(titleOf(records[Looked]), Filter)
            || TextFilterMatch(ranBy(records[Looked]), Filter))
            Matching.push_back(Looked);

    ExplorerPage page;
    page.Total = Matching.size();
    const std::size_t end = std::min(page.Total, query.First + query.Count);
    for (std::size_t i = query.First; i < end; ++i)
    {
        const std::size_t record = Matching[page.Total - 1 - i];
        page.Items.push_back({ .Key = std::format("{}", record), .Label = titleOf(records[record]),
                               .Current = records[record].Tick == replay.Moment(), .Note = ranBy(records[record]) });
    }
    return page;
}

std::optional<std::size_t> LogicHappenedList::RecordOfItem(std::string_view key)
{
    return NumberAfter(key, {});
}
