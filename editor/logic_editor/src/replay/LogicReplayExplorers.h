#pragma once

#include "workspaces/TreeOutline.h"
#include "workspaces/facets/ExplorerFacet.h"

#include <recording/PlayRecordingReader.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class LogicReplay;

// The recordings in `folder`, newest first, and under the open one the graphs that ran in it, each under the one
// it was run from. An open one of another folder comes first.
[[nodiscard]] std::vector<OutlineNode> LogicRecordingNodes(const std::filesystem::path& folder,
                                                           const LogicReplay& replay);
struct LogicRecordingChosen
{
    // Of a recording; empty for a lane of the open one.
    std::filesystem::path File;
    std::optional<std::uint32_t> Lane;
};
[[nodiscard]] LogicRecordingChosen LogicRecordingOfNode(std::string_view key);
// None in a folder with none.
[[nodiscard]] std::optional<std::filesystem::path> LatestRecordingIn(const std::filesystem::path& folder);

// All that a recording holds, of every kind, as a list with the latest first: a page at a time of what says `Filter`.
class LogicHappenedList
{
public:
    [[nodiscard]] ExplorerPage Explore(const LogicReplay& replay, const ExplorerQuery& query);
    // The record's place in the recording, by the key of its item.
    [[nodiscard]] static std::optional<std::size_t> RecordOfItem(std::string_view key);

private:
    // LogicReplay::Opening of the recording it is about.
    std::uint64_t Of = 0;
    std::string Filter;
    // Records looked at, and those of them that match, in order.
    std::size_t Looked = 0;
    std::vector<std::size_t> Matching;
};
