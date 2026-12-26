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
    return ReadLogicSignalName(authored, "signal", where, announce.With.emplace_back(), reading)
        && ReadAuthoredValue(*authored.Find("at"), where, announce.At.emplace(), reading) && SetLogicBody(out, std::move(announce));
}

constexpr std::array<LogicStepMember, 1> kMembers = { {
    { .Name = "at", .Form = LogicMemberForm::Entity, .Label = "At", .Summary = "The entity whose graph it signals.",
      .Needed = true },
} };
} // namespace

const LogicStepKind kSignalStep{
    .What = { .Name = "signal",
              .Form = LogicMemberForm::Tag,
              .Label = "Signal a graph",
              .Summary = "Starts whatever an entity's graph does when it is signalled by this name." },
    .Part = LogicStepPart::Act,
    .Phrase = "Signal {at}: {signal}",
    .Members = kMembers,
    .InCommands = true,
    .Read = ReadSignalStep,
    .Result = nullptr,
    .Compile = CompileAnnounceEvent,
    .Run = RunAnnounceEvent,
};
