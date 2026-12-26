#pragma once

#include <authored/AuthoredEvaluator.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <logic/steps/CompiledLogicSteps.h>
#include <logic/steps/LogicStepDesc.h>
#include <logic/steps/LogicStepMember.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

class LogicStepCompilation;
class LogicStepReading;
struct LogicStepEnvironment;
struct LogicStepRun;

// Which part of a flow a kind of step is.
enum class LogicStepPart : std::uint8_t
{
    // A flow begins at it. Nothing leads to it.
    Start,
    // It does something, and the flow goes on in the same tick.
    Act,
    // It keeps something so, and the flow goes on in the same tick.
    Hold,
    // The flow stops at it until a later tick, always: it never passes in the tick it is reached.
    Wait,
    // It starts steps of its own, and goes on once they have ended.
    Join,
    // It runs another graph, and goes on once that has ended.
    RunGraph,
    // The flow ends at it.
    Finish,
};

// What came of running a step.
struct LogicStepResult
{
    enum class Kind : std::uint8_t
    {
        GoOn,
        // It could not do it: `Answer` says why.
        Failed,
        GoToState,
        EndGraph,
    };

    Kind What = Kind::GoOn;
    std::uint16_t Exit = 0;
    VerbAnswer Answer{};
    std::uint16_t State = 0;
    // The verb that refused, for whoever reports it.
    VerbId Verb{};
};

// Everything one kind of step is. Each is defined in its own file and listed in
// LogicStepKinds.cpp; the reader, compiler and runner know no kind by name.
struct LogicStepKind
{
    // The member that says a step is of this kind.
    LogicStepMember What;
    LogicStepPart Part = LogicStepPart::Act;
    // How one reads, over the members it takes: AuthoredPhrase.h.
    std::string_view Phrase;
    // The other members it takes, beside those every step has.
    std::span<const LogicStepMember> Members;
    // Whether a response's list of commands may have it.
    bool InCommands = false;

    bool (*Read)(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading);
    // What it answers, as a record or value a later step reads. Null when it answers nothing.
    std::optional<DataFieldSchema> (*Result)(const LogicStepDesc& desc, const LogicStepEnvironment& environment);
    // Sets `out.Body`. False once it has reported why it cannot.
    bool (*Compile)(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                    CompiledLogicStep& out);
    // Null for a kind that needs its flow kept, to hold, wait or join. Its compiled form is then its
    // part's, from KeptLogicSteps.h, and whoever keeps the flow carries it out.
    LogicStepResult (*Run)(const CompiledLogicStep& step, LogicStepRun& run);
};

[[nodiscard]] std::span<const LogicStepKind* const> LogicStepKinds();
// The kind `authored` is, by the member it has. Null when it has none.
[[nodiscard]] const LogicStepKind* LogicStepKindOf(const JsonValue& authored);

// A kind's own description or compiled form, which only the kind reads back.
template<typename Body, typename Step>
[[nodiscard]] const Body& LogicBodyOf(const Step& step)
{
    return *static_cast<const Body*>(step.Body.get());
}

template<typename Body, typename Step>
bool SetLogicBody(Step& step, Body body)
{
    step.Body = std::make_shared<const Body>(std::move(body));
    return true;
}
