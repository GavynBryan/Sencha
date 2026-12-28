#pragma once

#include "rehearsal/RehearsalPropertySource.h"

#include <memory>
#include <string_view>
#include <vector>

class LogicReplayDesk;

// What the graph waits for now, and what a person did to it, each of which can be undone.
class RehearsalProgressSection final : public RehearsalPropertySource
{
public:
    RehearsalProgressSection(const std::shared_ptr<LogicRehearsal>& rehearsal, const DataDocumentStore& documents,
                             const LogicReplayDesk& replays)
        : RehearsalPropertySource(rehearsal, documents)
        , Replays(replays)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view, std::string_view) override { return PropertyEditResult::Gone; }
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    [[nodiscard]] PropertyNode WaitsRow() const;
    [[nodiscard]] PropertyNode DoneRow() const;

    const LogicReplayDesk& Replays;
};
