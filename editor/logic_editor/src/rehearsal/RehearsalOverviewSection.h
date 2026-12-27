#pragma once

#include "rehearsal/RehearsalPropertySource.h"

#include <memory>
#include <string_view>
#include <vector>

class LogicReplayDesk;

// What is rehearsed, and what keeps it from going on.
class RehearsalOverviewSection final : public RehearsalPropertySource
{
public:
    RehearsalOverviewSection(const std::shared_ptr<LogicRehearsal>& rehearsal, const DataDocumentStore& documents,
                             LogicReplayDesk& replays)
        : RehearsalPropertySource(rehearsal, documents)
        , Replays(replays)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view, std::string_view) override { return PropertyEditResult::Gone; }
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    PropertyEditResult GoOnFromHere();

    LogicReplayDesk& Replays;
};
