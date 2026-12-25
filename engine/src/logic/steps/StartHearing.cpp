#include "StartHearing.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepCompiler.h>

bool ReadIfRunning(const JsonValue& authored, std::string_view where, bool& restarts,
                   const AuthoredDescReading& reading)
{
    const std::string text =
        authored.Find(kIfRunningMember) != nullptr ? AuthoredTextMember(authored, kIfRunningMember) : "ignore";
    restarts = text == "restart";
    return restarts || text == "ignore" || reading.Refuse(where, "'if_running' is \"ignore\" or \"restart\"");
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
