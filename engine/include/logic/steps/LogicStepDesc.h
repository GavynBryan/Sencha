#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct LogicStepKind;

// One step of authored logic as content writes it, World-independent. A graph wires
// its steps by key; a response's commands are steps in a line. What each kind of step
// means is its entry's: LogicStepKind.

// Where a step leads. A step's first exit is always its `next`.
struct LogicExitDesc
{
    // Where it is written: "then", "on_refused.full", "options.1.do", "all_of.2".
    std::string Name;
    // The step it leads to. Empty ends the flow for `next`; any other then leads where LikeExit does.
    std::string To;
    std::size_t LikeExit = 0;
    // It starts steps this one joins again, rather than leading away.
    bool Inside = false;
};

// How a step that starts others goes on: once all of them have ended, once one has,
// or once each entity of a list has been worked through.
enum class LogicJoin : std::uint8_t
{
    None,
    All,
    First,
    Each,
};

// What the shape of a graph depends on, whatever the step does.
struct LogicStepShape
{
    LogicJoin Join = LogicJoin::None;
    // Each: the list slot, and whether its entities are worked through at once.
    std::string List;
    bool Together = true;
    // The state it goes to.
    std::string State;
    // It begins a flow as its state is entered, not when something happens.
    bool OnEntering = false;
    // It never takes `next` itself, which is only where an exit with no step of its own leads.
    bool NextIsDefault = false;
};

struct LogicStepDesc
{
    std::string Key;
    // Null when it could not be read. It is kept, so what follows it does not close up over it.
    const LogicStepKind* Kind = nullptr;
    // What it acts on, for a log: the verb, the event, the state.
    std::string About;
    // What the step's result is called afterwards; empty when unnamed.
    std::string As;
    // A failure with no exit of its own ends the flow instead of going on.
    bool StopsOnFailure = false;
    std::vector<LogicExitDesc> Exits;
    LogicStepShape Shape;
    // The kind's own description.
    std::shared_ptr<const void> Body;

    // Where an exit leads once another stands in for one left out; empty ends the flow.
    [[nodiscard]] std::string_view LeadsTo(std::size_t exit) const
    {
        while (exit != 0 && Exits[exit].To.empty() && !Exits[exit].Inside)
            exit = Exits[exit].LikeExit;
        return Exits[exit].To;
    }
    [[nodiscard]] bool TakesExit(std::size_t exit) const { return exit != 0 || !Shape.NextIsDefault; }
};
