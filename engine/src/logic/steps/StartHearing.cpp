#include "StartHearing.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepCompiler.h>

bool ReadIfRunning(const JsonValue& authored, std::string_view where, bool& restarts, const LogicStepReading& reading)
{
    std::size_t chosen = 0;
    const bool read = reading.Choice(authored, kIfRunning, where, chosen);
    restarts = chosen == 1;
    return read;
}

std::optional<DataFieldSchema> StartHearingResult(const LogicStepDesc& desc, const LogicStepEnvironment& environment)
{
    return HeardEventPayload(LogicBodyOf<StartHearingDesc>(desc).Event, environment.Events);
}

bool CompileStartHearing(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                         CompiledLogicStep& out)
{
    const StartHearingDesc& authored = LogicBodyOf<StartHearingDesc>(desc);
    CompiledLogicStart compiled{ .OnEntering = false, .Restarts = authored.Restarts, .Heard = {} };
    return CompileHeardEvent(authored.Event, where, out.Result, compilation.Values,
                             compilation.Environment().Events, compiled.Heard)
        && SetLogicBody(out, std::move(compiled));
}
