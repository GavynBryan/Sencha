#pragma once

#include <logic/steps/HeardEvent.h>
#include <logic/steps/LogicStepKind.h>
#include <logic/steps/LogicStepReader.h>

#include <string_view>

// What a flow that an event begins does when the event comes again while it is still running.

inline constexpr std::string_view kIfRunningMember = "if_running";

struct StartHearingDesc
{
    HeardEventDesc Event;
    bool Restarts = false;
};

struct CompiledStartHearing
{
    CompiledHeardEvent Event;
    bool Restarts = false;
};

// "ignore", which it does unless told, or "restart".
bool ReadIfRunning(const JsonValue& authored, std::string_view where, bool& restarts,
                   const AuthoredDescReading& reading);

bool CompileStartHearing(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                         CompiledLogicStep& out);
[[nodiscard]] std::optional<DataFieldSchema> StartHearingResult(const LogicStepDesc& desc,
                                                                const LogicStepEnvironment& environment);
