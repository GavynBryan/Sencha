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

constexpr std::array<LogicStepMember, 2> kMembers = { {
    { .Name = "at", .Form = LogicMemberForm::Entity, .Label = "At",
      .Summary = "The entity it happens at. Left out, it is this one." },
    { .Name = "with", .Form = LogicMemberForm::Fields },
} };
} // namespace

const LogicStepKind kAnnounceStep{
    .What = { .Name = "announce",
              .Form = LogicMemberForm::Event,
              .Label = "Announce an event",
              .Summary = "Tells everyone listening that an event happened, at this entity or another." },
    .Part = LogicStepPart::Act,
    .Phrase = "Announce that {announce}",
    .Members = kMembers,
    .InCommands = true,
    .Read = ReadAnnounceStep,
    .Result = nullptr,
    .Compile = CompileAnnounceEvent,
    .Run = RunAnnounceEvent,
};
