#include "AnnounceEvent.h"
#include "LogicStepKindList.h"

#include <logic/steps/LogicStepReader.h>

#include <array>

namespace
{
bool ReadAnnounceStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out,
                      LogicStepReading& reading)
{
    AnnounceEventDesc announce;
    const JsonValue* at = authored.Find("at");
    return reading.Name(authored, "announce", "a declared event", where, announce.Event)
        && (at == nullptr || ReadAuthoredValue(*at, where, announce.At.emplace(), reading))
        && ReadAuthoredArguments(authored.Find("with"), where, announce.With, reading)
        && SetLogicBody(out, std::move(announce));
}

constexpr std::array<std::string_view, 2> kMembers = { "at", "with" };
} // namespace

const LogicStepKind kAnnounceStep{
    .Member = "announce",
    .Label = "Announce an event",
    .Summary = "Tells everyone listening that an event happened, at this entity or another.",
    .Part = LogicStepPart::Act,
    .Members = kMembers,
    .InCommands = true,
    .Read = ReadAnnounceStep,
    .Result = nullptr,
    .Compile = CompileAnnounceEvent,
    .Run = RunAnnounceEvent,
};
