#pragma once

#include <logic/graph/LogicGraphRunner.h>

#include <string>
#include <vector>

// Appends a line for each thing a graph is in the middle of: the ways out of each state it is in,
// what each flow waits for and how that stands now, and each hold that is not simply held.
void DescribeWhatLogicGraphWaitsFor(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch,
                                    std::vector<std::string>& lines);
