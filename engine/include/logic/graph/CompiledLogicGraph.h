#pragma once

#include <authored/AuthoredCondition.h>
#include <core/metadata/DataSchema.h>
#include <logic/graph/LogicGraphShape.h>
#include <logic/steps/CompiledLogicSteps.h>
#include <logic/steps/HeardEvent.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// A graph as one World compiled it, with every graph it runs unfolded into one table.

inline constexpr std::uint16_t kNoLogicState = 0xFFFF;
// The input every graph in the table reads its own entity at.
inline constexpr std::uint16_t kLogicSelfInput = 0;

struct CompiledLogicExit
{
    std::string Key;
    // Its event is invalid for an exit that asks only its conditions, `Heard.When`.
    CompiledHeardEvent Heard;
    // Among the graph's own states; kNoLogicState ends the graph.
    std::uint16_t To = kNoLogicState;
};

struct CompiledLogicState
{
    // The whole way to it: "fight/wave/spawning".
    std::string Key;
    std::uint16_t FirstStep = 0;
    // Where its holds begin among them, and where its steps end.
    std::uint16_t FirstHold = 0;
    std::uint16_t EndStep = 0;
    std::vector<CompiledLogicExit> Exits;
};

struct CompiledLogicSlot
{
    std::string Key;
    DataFieldSchema Field;
    std::uint16_t Input = kNoAuthoredInput;
    bool Optional = false;
};

struct CompiledLogicVariable
{
    std::string Key;
    DataFieldSchema Field;
    std::uint16_t Input = kNoAuthoredInput;
    // Read as the graph starts, once its slots are filled.
    CompiledAuthoredValue Starts;
};

// One of the graphs in the table: its own first, then one for each step that runs another.
struct CompiledLogicGraphPart
{
    std::string Asset;
    std::vector<CompiledLogicState> States;
    std::uint16_t Start = 0;
    std::vector<CompiledLogicSlot> Slots;
    std::vector<CompiledLogicVariable> Variables;
    // The step that runs it, and the part that step is in; none for the first.
    std::uint16_t RunBy = kNoLogicStep;
    std::uint16_t Within = 0;
    // The frame it keeps everything in, and its place among the graph's runs for the first instance of it.
    std::uint16_t Frame = 0;
    std::uint16_t FirstRun = 0;
};

// An event something in the graph listens for.
struct LogicGraphHears
{
    AuthoredEventId Event;
    // Somewhere other than at its own entity or one its slots are given.
    bool Elsewhere = false;

    friend bool operator==(const LogicGraphHears&, const LogicGraphHears&) = default;
};

struct CompiledLogicGraph
{
    CompiledLogicSteps Table;
    // Each after the part it is within.
    std::vector<CompiledLogicGraphPart> Parts;
    // How many of its parts can run at once, over every instance.
    std::uint16_t Runs = 0;
    LogicGraphMeasure Measure;
    // The data assets it was made from, its own and those its steps name, there or not.
    std::vector<std::string> Data;
    // By event, each once.
    std::vector<LogicGraphHears> Hears;
    // Of its steps and states and how much room it needs. Two machines with the same one mean the same by a place in it.
    std::uint64_t Digest = 0;

    [[nodiscard]] const LogicGraphHears* FindHears(AuthoredEventId event) const
    {
        const auto found = std::ranges::lower_bound(Hears, event, {}, &LogicGraphHears::Event);
        return found != Hears.end() && found->Event == event ? &*found : nullptr;
    }
};
