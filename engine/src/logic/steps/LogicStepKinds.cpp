#include "LogicStepKindList.h"

#include <algorithm>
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

const LogicStepKind* LogicStepKindOf(const JsonValue& authored)
{
    if (!authored.IsObject())
        return nullptr;
    const auto found = std::ranges::find_if(
        LogicStepKinds(), [&](const LogicStepKind* kind) { return authored.Find(kind->What.Name) != nullptr; });
    return found != LogicStepKinds().end() ? *found : nullptr;
}
