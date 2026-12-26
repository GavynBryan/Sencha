#pragma once

#include "decision/DecisionTrial.h"
#include "properties/PropertySource.h"

#include <vector>

// What became of each way out and each tactic of a trial, and what every rule that was asked came to.
class TrialReasonProperties final : public ReadOnlyPropertySource
{
public:
    // Both must outlive this; the steps are of the trial as it is bound now.
    TrialReasonProperties(const DecisionTrial& trial, const std::vector<TrialStep>& steps)
        : Trial(trial)
        , Steps(steps)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;

private:
    const DecisionTrial& Trial;
    const std::vector<TrialStep>& Steps;
};
