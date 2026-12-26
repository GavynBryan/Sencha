#pragma once

#include "workspaces/facets/TimelineFacet.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

class LogicReplay;

// A replay's clock for the deck: the states its graph was in, and where something of it failed. However much was
// recorded, no more is made than the deck has room to show apart: what lies closer together is told as one.
class LogicReplayTimeline
{
public:
    [[nodiscard]] WorkspaceTimelineFacet Of(const LogicReplay& replay);

    // The tick a mark or a span is about, by its key.
    [[nodiscard]] static std::optional<std::uint64_t> TickOf(std::string_view key);

private:
    // What was last made, and what of: the marks and spans stay as they are while only the moment moves.
    WorkspaceTimelineFacet Made;
    std::filesystem::path File;
    std::optional<std::uint32_t> Lane;
    std::uint64_t Through = 0;
};
