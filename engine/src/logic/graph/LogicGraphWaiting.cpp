#include <logic/graph/LogicGraphWaiting.h>

#include "HeardNow.h"
#include "LogicGraphMemory.h"

#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredValueText.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <format>
#include <span>
#include <string_view>
#include <utility>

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

    LogicGraphListening Listening(const CompiledHeardEvent& heard, LogicPlace place)
    {
        LogicGraphListening listening{ .Event = heard.Event.Slot, .Anywhere = heard.Anywhere };
        if (!heard.Anywhere)
            listening.At = EntityAt(heard, place);
        const AuthoredEventDefinition* event = Host.Events.Registry().Get(heard.Event.Slot);
        if (event == nullptr)
            return listening;
        listening.With.resize(event->Payload.Children.size());
        for (const std::uint16_t field : std::span(heard.When).first(heard.Fields))
            listening.With[MemberOf(field)] = AskedOf(field, place);
        return listening;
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
        std::string text;
        for (const std::uint16_t field : std::span(heard.When).first(heard.Fields))
        {
            const AuthoredValue asked = AskedOf(field, place);
            text += std::format("{} {} {}", text.empty() ? " with" : ",", event.Payload.Children[MemberOf(field)].Key,
                                asked.IsNone() ? "not known" : AuthoredValueText(asked, Host.Tags));
        }
        return text;
    }

    // The member of the payload the condition at `field` is about, and what that has to be; none while it is not known.
    [[nodiscard]] std::size_t MemberOf(std::uint16_t field) const
    {
        return static_cast<std::size_t>(Run.Graph->Table.Conditions[field].Subject.Member);
    }
    AuthoredValue AskedOf(std::uint16_t field, LogicPlace place)
    {
        const LogicGraphMemory memory(Run, Host.Entities, place);
        AuthoredValue value;
        const CompiledAuthoredValue& with = Run.Graph->Table.Conditions[field].Comparisons.front().With;
        return Scratch.Evaluator.Read(with, LogicReadContext(Host, memory), value) ? value : AuthoredValue{};
    }
    EntityId EntityAt(const CompiledHeardEvent& heard, LogicPlace place)
    {
        const LogicGraphMemory memory(Run, Host.Entities, place);
        AuthoredValue at;
        EntityId entity;
        (void)Scratch.Evaluator.Read(heard.At, LogicReadContext(Host, memory), at);
        return at.TryGetEntity(entity) ? entity : EntityId{};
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

std::vector<LogicGraphListening> EventsLogicGraphListensFor(LogicGraphRun& run, const LogicGraphHost& host,
                                                            LogicGraphScratch& scratch)
{
    std::vector<LogicGraphListening> all;
    WaitingReport report(run, host, scratch);
    (void)AnyEventHeardNow(run, [&](const CompiledHeardEvent& heard, LogicPlace place) {
        LogicGraphListening listening = report.Listening(heard, place);
        if (std::ranges::find(all, listening) == all.end())
            all.push_back(std::move(listening));
        return false;
    });
    return all;
}
