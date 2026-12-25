#include "LogicStepKindList.h"

#include <array>

std::span<const LogicStepKind* const> LogicStepKinds()
{
    // In the order a picker lists them.
    static constexpr std::array kKinds = {
        &kOnEnterStep,
        &kOnEventStep,
        &kOnSignalStep,
        &kVerbStep,
        &kSetStep,
        &kSignalStep,
        &kAnnounceStep,
        &kHoldStep,
        &kIfStep,
        &kChooseStep,
        &kWaitStep,
        &kWaitForStep,
        &kWaitUntilStep,
        &kWaitHoldStep,
        &kAllOfStep,
        &kFirstOfStep,
        &kForEachStep,
        &kGraphStep,
        &kGoToStep,
        &kEndStep,
    };
    return kKinds;
}
