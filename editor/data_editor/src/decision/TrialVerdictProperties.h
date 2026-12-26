#pragma once

#include "decision/DecisionTrial.h"
#include "properties/PropertySource.h"

#include <vector>

// What the agent of a trial comes to do, and in a line why.
class TrialVerdictProperties final : public ReadOnlyPropertySource
{
public:
    // Both must outlive this; the steps are of the trial as it is bound now.
    TrialVerdictProperties(const DecisionTrial& trial, const std::vector<TrialStep>& steps)
        : Trial(trial)
        , Steps(steps)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;

private:
    const DecisionTrial& Trial;
    const std::vector<TrialStep>& Steps;
};
