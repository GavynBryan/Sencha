#pragma once

#include "decision/DecisionTrial.h"
#include "properties/PropertySource.h"

#include <vector>

// What the agent of a trial does, and why: the exit it takes, the tactic it chooses, and what every rule that was
// asked came to.
class TrialOutcomeProperties final : public ReadOnlyPropertySource
{
public:
    explicit TrialOutcomeProperties(const DecisionTrial& trial)
        : Trial(trial)
    {
    }

    // Of the trial as it is bound now.
    void Show(std::vector<TrialStep> steps) { Steps = std::move(steps); }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;

private:
    const DecisionTrial& Trial;
    std::vector<TrialStep> Steps;
};
