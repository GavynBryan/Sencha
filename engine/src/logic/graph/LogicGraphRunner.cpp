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
