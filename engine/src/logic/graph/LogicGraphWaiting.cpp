#include <logic/graph/LogicGraphWaiting.h>

#include "LogicGraphMemory.h"

#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredValueText.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <format>
#include <span>
#include <string_view>

namespace
{
class WaitingReport
{
public:
    WaitingReport(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch)
        : Run(run)
        , Host(host)
        , Scratch(scratch)
    {
    }

    std::string Exit(const LogicPartRun& part, const CompiledLogicExit& exit)
    {
        const LogicPlace place{ .Frame = Run.PartOf(part).Frame, .Instance = part.Instance };
        if (exit.Heard.Event.IsValid())
            return std::format("  leaves {} by '{}' on {}", Run.StateOf(part).Key, exit.Key, Event(exit.Heard, place));
        return std::format("  leaves {} by '{}' when{}", Run.StateOf(part).Key, exit.Key,
                           Conditions(exit.Heard.When, place));
    }

    std::string Flow(const LogicFlow& flow)
    {
        const CompiledLogicStep& step = Run.StepOf(flow.At);
        if (flow.Is == LogicFlow::Status::Leaving)
            return std::format("  {} goes to its state in the next tick", step.Key);
        if (step.Kind->Part == LogicStepPart::RunGraph)
            return std::format("  {} waits for the graph it runs to end", step.Key);
        if (flow.Is != LogicFlow::Status::Waiting)
            return std::format("  {} waits for {} it started", step.Key,
                               flow.Children == 1 ? "1 flow" : std::format("{} flows", flow.Children));
        const LogicPlace place{ .Frame = step.Frame, .Instance = flow.Instance };
        const CompiledLogicWait& wait = LogicBodyOf<CompiledLogicWait>(step);
        if (wait.Time)
            return std::format("  {} waits {:.2f} s more", step.Key,
                               static_cast<double>(flow.Until - std::min(flow.Until, Run.Now)) * Host.TickSeconds);
        if (wait.Heard.Event.IsValid())
            return std::format("  {} waits for {}", step.Key, Event(wait.Heard, place));
        if (wait.Hold != kNoLogicStep)
            return std::format("  {} waits for {} to complete", step.Key, Run.StepOf(wait.Hold).Key);
        return std::format("  {} waits until{}", step.Key, Conditions(wait.Until, place));
    }

    std::string Hold(const LogicHold& hold) const
    {
        const CompiledLogicStep& step = Run.StepOf(hold.Step);
        const std::string_view stands = hold.Is == LogicHold::Status::Waiting ? "waits for what it is on to be here"
            : hold.Is == LogicHold::Status::Failed                              ? "failed"
                                                                                : "completed";
        return std::format("  {} ({}) {}", step.Key, step.About, stands);
    }

private:
    std::string Event(const CompiledHeardEvent& heard, LogicPlace place)
    {
        const AuthoredEventDefinition* event = Host.Events.Registry().Get(heard.Event.Slot);
        if (event == nullptr)
            return "an unknown event";
        const std::string name =
            std::format("'{}'{}{}", event->Name, Fields(heard, *event, place), heard.Anywhere ? " anywhere" : "");
        const std::span<const std::uint16_t> terms = TermsOf(heard);
        return terms.empty() ? name : std::format("{} when{}", name, Conditions(terms, place, heard.Payload));
    }

    // What it says to be the one listened for: " with signal Storm.Calm".
    std::string Fields(const CompiledHeardEvent& heard, const AuthoredEventDefinition& event, LogicPlace place)
    {
        const LogicGraphMemory memory(Run, Host.Entities, place);
        const AuthoredReadContext context = LogicReadContext(Host, memory);
        std::string text;
        for (const std::uint16_t field : std::span(heard.When).first(heard.Fields))
        {
            const CompiledAuthoredCondition& asked = Run.Graph->Table.Conditions[field];
            AuthoredValue value;
            const bool known = Scratch.Evaluator.Read(asked.Comparisons.front().With, context, value);
            text += std::format("{} {} {}", text.empty() ? " with" : ",",
                                event.Payload.Children[static_cast<std::size_t>(asked.Subject.Member)].Key,
                                known ? AuthoredValueText(value, context.Tags) : "not known");
        }
        return text;
    }

    // What is asked of `unheard`, an event yet to come, is not known.
    std::string Conditions(std::span<const std::uint16_t> conditions, LogicPlace place,
                           std::uint16_t unheard = kNoAuthoredInput)
    {
        LogicGraphMemory memory(Run, Host.Entities, place);
        memory.OfferUnheard(unheard);
        std::string text;
        for (std::size_t i = 0; i < conditions.size(); ++i)
        {
            const ConditionAnswer answer =
                Scratch.Evaluator.Answer(Run.Graph->Table.Conditions, conditions[i], LogicReadContext(Host, memory));
            text += std::format(" {}: {};", LogicConditionName(i), ConditionAnswerText(answer));
        }
        return text;
    }

    LogicGraphRun& Run;
    const LogicGraphHost& Host;
    LogicGraphScratch& Scratch;
};
} // namespace

void DescribeWhatLogicGraphWaitsFor(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch,
                                    std::vector<std::string>& lines)
{
    if (run.HasEnded())
    {
        lines.emplace_back("  it has ended");
        return;
    }
    WaitingReport report(run, host, scratch);
    for (const LogicPartRun& part : run.Parts)
    {
        if (part.Is != LogicPartRun::Status::Running)
            continue;
        lines.push_back(std::format("  is in state {}", run.StateOf(part).Key));
        for (const CompiledLogicExit& exit : run.StateOf(part).Exits)
            lines.push_back(report.Exit(part, exit));
    }
    for (const LogicFlow& flow : run.Flows)
        if (flow.Is != LogicFlow::Status::Free && flow.At != kNoLogicStep)
            lines.push_back(report.Flow(flow));
    for (const LogicHold& hold : run.Holds)
        if (hold.Is != LogicHold::Status::Free && hold.Is != LogicHold::Status::Held)
            lines.push_back(report.Hold(hold));
}
