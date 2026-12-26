#pragma once

#include <logic/steps/HeardEvent.h>
#include <logic/steps/LogicStepKind.h>
#include <logic/steps/LogicStepReader.h>

#include <array>
#include <string_view>

// What a flow that an event begins does when the event comes again while it is still running.

inline constexpr std::array<LogicMemberChoice, 2> kIfRunningChoices = { {
    { "ignore", "Carry on" },
    { "restart", "Start again" },
} };
inline constexpr LogicStepMember kIfRunning{ .Name = "if_running", .Form = LogicMemberForm::Choice,
                                             .Label = "If still running",
                                             .Summary = "What its flow does when it happens again meanwhile.",
                                             .Choices = kIfRunningChoices };

struct StartHearingDesc
{
    HeardEventDesc Event;
    bool Restarts = false;
};

bool ReadIfRunning(const JsonValue& authored, std::string_view where, bool& restarts, const LogicStepReading& reading);

// Compiles to a CompiledLogicStart.
bool CompileStartHearing(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                         CompiledLogicStep& out);
[[nodiscard]] std::optional<DataFieldSchema> StartHearingResult(const LogicStepDesc& desc,
                                                                const LogicStepEnvironment& environment);
