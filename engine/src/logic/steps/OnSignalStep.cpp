#include "LogicStepKindList.h"
#include "StartHearing.h"

#include <logic/steps/LogicSignal.h>

#include <array>

namespace
{
bool ReadOnSignalStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out,
                      LogicStepReading& reading)
{
    StartHearingDesc start;
    start.Event.Event = std::string(kLogicSignalEvent);
    AuthoredArgumentDesc& signal = start.Event.With.emplace_back();
    return ReadLogicSignalName(authored, "on_signal", where, signal, reading)
        && reading.OptionalName(authored, "as", "the signal", where, out.As)
        && ReadIfRunning(authored, where, start.Restarts, reading) && SetLogicBody(out, std::move(start));
}

constexpr std::array kMembers = { kHeardAs, kIfRunning };
} // namespace

const LogicStepKind kOnSignalStep{
    .What = { .Name = "on_signal",
              .Form = LogicMemberForm::Tag,
              .Label = "When signalled",
              .Summary = "Begins a flow when another graph, or a response, signals this one." },
    .Part = LogicStepPart::Start,
    .Phrase = "When signalled {on_signal}",
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadOnSignalStep,
    .Result = StartHearingResult,
    .Compile = CompileStartHearing,
    .Run = nullptr,
};
