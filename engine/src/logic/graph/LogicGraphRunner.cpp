#include <logic/graph/LogicGraphRunner.h>

#include "LogicGraphTick.h"

std::size_t TickLogicGraph(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch)
{
    return LogicGraphTick(run, host, scratch).Do();
}

void StopLogicGraph(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch)
{
    LogicGraphTick(run, host, scratch).Stop();
}

void RecordWhereLogicGraphIs(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch)
{
    LogicGraphTick tick(run, host, scratch);
    for (std::uint16_t part = 0; part < run.Parts.size(); ++part)
        if (run.Parts[part].Is == LogicPartRun::Status::Running && run.Parts[part].State != kNoLogicState)
            tick.RecordStanding(part);
}

bool LogicGraphWouldAct(LogicGraphRun& run, const LogicHeardEvent& heard, const LogicGraphHost& host,
                        LogicGraphScratch& scratch)
{
    return run.IsStarted() && LogicGraphTick(run, host, scratch).WouldAct(heard);
}

ConditionAnswer LogicGraphListensFor(LogicGraphRun& run, const LogicHeardEvent& heard, const LogicGraphHost& host,
                                     LogicGraphScratch& scratch)
{
    return run.IsStarted() ? LogicGraphHearing(run, host, scratch).IsListenedFor(heard) : ConditionAnswer::No;
}
