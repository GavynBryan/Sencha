#pragma once

#include "properties/PropertySource.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

class LogicReplay;
class LogicWorkbench;

// The open recording on a card: which run of the graph is played, what the recording does not hold, and what the
// selected part did up to the moment, each of which can be gone to.
class LogicReplayProperties final : public ReadOnlyPropertySource
{
public:
    LogicReplayProperties(const LogicReplay& replay, LogicWorkbench& workbench,
                          std::function<void(std::uint64_t tick)> goTo)
        : Replay(replay)
        , Workbench(workbench)
        , GoTo(std::move(goTo))
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    void AppendWhatIsMissing(std::vector<PropertyNode>& nodes) const;
    // Places in the recording's records of the last things the selection did, the latest first.
    [[nodiscard]] std::vector<std::size_t> LatestOfSelected() const;

    const LogicReplay& Replay;
    LogicWorkbench& Workbench;
    std::function<void(std::uint64_t tick)> GoTo;
};
