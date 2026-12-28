#pragma once

#include <authored/AuthoredEventId.h>
#include <authored/AuthoredValue.h>
#include <ecs/EntityId.h>
#include <logic/graph/LogicGraphRunner.h>

#include <string>
#include <vector>

// Appends a line for each thing a graph is in the middle of: the ways out of each state it is in,
// what each flow waits for and how that stands now, and each hold that is not simply held.
void DescribeWhatLogicGraphWaitsFor(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch,
                                    std::vector<std::string>& lines);

// An event that would bring a running graph on if it happened now, before what else is asked of it.
struct LogicGraphListening
{
    AuthoredEventId Event{};
    // Where it has to happen. Without `Anywhere`, no entity is one that cannot be told yet.
    bool Anywhere = false;
    EntityId At{};
    // What each field of its payload has to be, in order; none for anything, and for what cannot be told yet.
    std::vector<AuthoredValue> With{};

    friend bool operator==(const LogicGraphListening&, const LogicGraphListening&) = default;
};

// Each once, though several things in the graph may listen for it.
[[nodiscard]] std::vector<LogicGraphListening> EventsLogicGraphListensFor(LogicGraphRun& run, const LogicGraphHost& host,
                                                                          LogicGraphScratch& scratch);
