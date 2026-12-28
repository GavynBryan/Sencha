#include "replay/LogicReplayExplorers.h"

#include "replay/LogicReplay.h"
#include "text/NumberAfter.h"
#include "text/PathLeaf.h"
#include "text/TextFilterMatch.h"

#include <core/io/FilesByAge.h>
#include <logic/graph/LogicGraphRecording.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
constexpr std::string_view kFile = "file:";
constexpr std::string_view kLane = "lane:";

std::vector<std::filesystem::path> RecordingsIn(const std::filesystem::path& folder)
{
    return FilesNewestFirst(
        folder, [](const std::filesystem::path& file) { return file.extension() == kPlayRecordingExtension; });
}

std::string LaneTitle(const PlayLane& lane)
{
    const std::string_view ran = PathLeaf(lane.Asset);
    return lane.Label.empty() ? std::string(ran) : std::format("{} ({})", ran, lane.Label);
}

// The nearest graph that `lane` was run from, whatever of another kind is between them.
std::optional<std::uint32_t> GraphAround(const std::vector<PlayLane>& lanes, std::uint32_t lane)
{
    std::optional<std::uint32_t> around = lanes[lane].Within;
    while (around && lanes[*around].Kind != kLogicGraphLane)
        around = lanes[*around].Within;
    return around;
}

void AppendLanes(const LogicReplay& replay, std::vector<OutlineNode>& nodes)
{
    struct Placed
    {
        std::uint32_t Lane = 0;
        int Depth = 1;
    };
    const std::vector<PlayLane>& lanes = replay.Recording().Lanes();
    std::vector<std::vector<std::uint32_t>> inside(lanes.size());
    std::vector<Placed> next;
    // From the last, so that the first is the one taken first.
    for (std::uint32_t lane = static_cast<std::uint32_t>(lanes.size()); lane-- > 0;)
        if (const auto around = GraphAround(lanes, lane); lanes[lane].Kind == kLogicGraphLane && around)
            inside[*around].push_back(lane);
        else if (lanes[lane].Kind == kLogicGraphLane)
            next.push_back({ .Lane = lane });
    while (!next.empty())
    {
        const Placed at = next.back();
        next.pop_back();
        const PlayLane& lane = lanes[at.Lane];
        nodes.push_back({ .Key = std::format("{}{}", kLane, at.Lane), .Label = LaneTitle(lane), .Depth = at.Depth,
                          .Current = replay.Lane() == at.Lane, .Note = std::format("on {}", lane.Entity) });
        for (const std::uint32_t within : inside[at.Lane])
            next.push_back({ .Lane = within, .Depth = at.Depth + 1 });
    }
}
} // namespace

std::vector<OutlineNode> LogicRecordingNodes(const std::filesystem::path& folder, const LogicReplay& replay)
{
    std::vector<std::filesystem::path> files = RecordingsIn(folder);
    const std::filesystem::path& open = replay.File();
    if (replay.IsOpen() && std::ranges::find(files, open) == files.end())
        files.insert(files.begin(), open);

    std::vector<OutlineNode> nodes;
    for (const std::filesystem::path& file : files)
    {
        const bool isOpen = replay.IsOpen() && file == open;
        nodes.push_back({ .Key = std::format("{}{}", kFile, file.string()), .Label = file.empty() ? "Rehearsal" : file.stem().string(),
                          .Current = isOpen && !replay.Lane() });
        if (isOpen)
            AppendLanes(replay, nodes);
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
    const std::vector<std::filesystem::path> found = RecordingsIn(folder);
    return !found.empty() ? std::optional(found.front()) : std::nullopt;
}

ExplorerPage LogicHappenedList::Explore(const LogicReplay& replay, const ExplorerQuery& query)
{
    const std::vector<PlayRecord>& records = replay.Recording().Records();
    if (Of != replay.Opening() || Filter != query.Filter)
        *this = {};
    Of = replay.Opening();
    Filter = query.Filter;
    const auto titleOf = [&](const PlayRecord& record) {
        return std::format("{:.2f} s  {}", replay.SecondsOf(record.Tick), DescribePlayRecord(record));
    };
    const auto ranBy = [&](const PlayRecord& record) {
        const PlayLane& lane = replay.Recording().Lanes()[record.Lane];
        return lane.Asset.empty() ? lane.Entity : std::format("{} on {}", LaneTitle(lane), lane.Entity);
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
