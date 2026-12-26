#pragma once

#include "properties/PropertySource.h"

struct DecisionSituation;
class DecisionTrial;

// The controls of a situation: what the agent is in and runs, an answer for each thing its profile asks, and what
// others and the level allow.
class SituationProperties final : public CommitOnlyPropertySource
{
public:
    // Both must outlive this.
    SituationProperties(const DecisionTrial& trial, DecisionSituation& situation)
        : Trial(trial)
        , Situation(situation)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    [[nodiscard]] PropertyNode Doing() const;
    [[nodiscard]] PropertyNode Knows() const;
    [[nodiscard]] PropertyNode Allowed() const;
    PropertyEditResult CommitAnswer(std::string_view key, std::string_view value);

    const DecisionTrial& Trial;
    DecisionSituation& Situation;
};
