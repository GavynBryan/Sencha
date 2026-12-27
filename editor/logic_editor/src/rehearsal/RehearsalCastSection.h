#pragma once

#include "rehearsal/RehearsalPropertySource.h"

#include <string_view>
#include <vector>

// What the graph is given to work with: who stands in for its slots, what they have, and its settings.
class RehearsalCastSection final : public RehearsalPropertySource
{
public:
    using RehearsalPropertySource::RehearsalPropertySource;

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;

private:
    [[nodiscard]] PropertyNode StandInsRow() const;
    PropertyEditResult SetComponents(std::string_view key, std::string_view names);
};
