#include "LogicStepKindList.h"
#include "StartHearing.h"

#include <array>

namespace
{
bool ReadOnEventStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    StartHearingDesc start;
    return reading.OptionalName(authored, "as", "the event", where, out.As)
        && ReadIfRunning(authored, where, start.Restarts, reading)
        && ReadHeardEvent(authored, "on_event", where, start.Event, reading) && SetLogicBody(out, std::move(start));
}

constexpr std::array kMembers = { kHeardAt, kHeardAnywhere, kHeardWith, kHeardWhen, kHeardAs, kIfRunning };
} // namespace

const LogicStepKind kOnEventStep{
    .What = { .Name = "on_event",
              .Form = LogicMemberForm::Event,
              .Label = "When something happens",
              .Summary = "Begins a flow when an event happens at an entity, or anywhere." },
    .Part = LogicStepPart::Start,
    .Phrase = kHeardPhrase,
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadOnEventStep,
    .Result = StartHearingResult,
    .Compile = CompileStartHearing,
    .Run = nullptr,
};
