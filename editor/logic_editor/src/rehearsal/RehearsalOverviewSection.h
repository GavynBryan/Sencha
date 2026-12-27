#pragma once

#include "rehearsal/RehearsalPropertySource.h"

#include <memory>
#include <string_view>
#include <vector>

class LogicReplayDesk;

// How a rehearsal stands: what the graph waits for, what a person did to it, and what it was given to work with.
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
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    void AppendWhereItStands(std::vector<PropertyNode>& nodes) const;
    [[nodiscard]] PropertyNode DoneRow() const;
    [[nodiscard]] PropertyNode StandInsRow() const;
    PropertyEditResult SetComponents(std::string_view key, std::string_view names);
    PropertyEditResult GoOnFromHere();

    LogicReplayDesk& Replays;
};
