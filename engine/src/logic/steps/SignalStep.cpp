#include "AnnounceEvent.h"
#include "LogicStepKindList.h"

#include <logic/steps/LogicSignal.h>
#include <logic/steps/LogicStepReader.h>

#include <array>

namespace
{
bool ReadSignalStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    AnnounceEventDesc announce;
    announce.Event = std::string(kLogicSignalEvent);
    const JsonValue* at = authored.Find("at");
    if (at == nullptr)
        return reading.Refuse(where, "'at' is the entity whose graph it signals");
    return ReadLogicSignalName(authored, "signal", where, announce.With.emplace_back(), reading)
        && ReadAuthoredValue(*at, where, announce.At.emplace(), reading) && SetLogicBody(out, std::move(announce));
}

constexpr std::array<std::string_view, 1> kMembers = { "at" };
} // namespace

const LogicStepKind kSignalStep{
    .Member = "signal",
    .Label = "Signal a graph",
    .Summary = "Starts whatever an entity's graph does when it is signalled by this name.",
    .Part = LogicStepPart::Act,
    .Members = kMembers,
    .InCommands = true,
    .Read = ReadSignalStep,
    .Result = nullptr,
    .Compile = CompileAnnounceEvent,
    .Run = RunAnnounceEvent,
};
