#pragma once

#include "LogicGraphMemory.h"

#include <logic/graph/LogicGraphRunner.h>
#include <logic/steps/HeardEvent.h>

#include <optional>

// Whether an event is one that part of a running graph listens for, from where it stands.
class LogicGraphHearing
{
public:
    LogicGraphHearing(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch)
        : Run(run)
        , Host(host)
        , Scratch(scratch)
    {
    }

    [[nodiscard]] bool Hears(const CompiledHeardEvent& listens, const LogicHeardEvent& heard, LogicPlace place);
    // What its terms say of `heard`; none when that is another event, or did not happen where it listens.
    [[nodiscard]] std::optional<ConditionsSettled> Judge(const CompiledHeardEvent& listens, const LogicHeardEvent& heard,
                                                         LogicPlace place);
    // Whether anything in the graph listens for it where it happened, in whatever state and on whatever terms.
    [[nodiscard]] ConditionAnswer IsListenedFor(const LogicHeardEvent& heard);
    // Keeps its payload where the steps after it read it.
    void Keep(const CompiledHeardEvent& listens, const LogicHeardEvent& heard, LogicPlace place);

    [[nodiscard]] PersistableRef InstigatorOf(const CompiledHeardEvent& listens, const LogicHeardEvent& heard) const;

private:
    // Not known where the place it listens at is a value this machine was not told.
    [[nodiscard]] ConditionAnswer HappenedThere(const CompiledHeardEvent& listens, const LogicHeardEvent& heard,
                                                LogicPlace place);

    LogicGraphRun& Run;
    const LogicGraphHost& Host;
    LogicGraphScratch& Scratch;
};
