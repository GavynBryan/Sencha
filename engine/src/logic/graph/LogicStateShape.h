#pragma once

#include <logic/graph/LogicGraphShape.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// One state's steps as nodes and wires. Check comes first; the rest is true of a state that passed.
class LogicStateShape
{
public:
    LogicStateShape(const LogicGraphDesc& graph, const LogicStateDesc& state, const LogicGraphsWithin& within);

    bool Check(std::vector<std::string>& errors);

    [[nodiscard]] LogicGraphMeasure Measure() const;
    // What entering the state can come to in the same tick: its flow steps, one flag for each.
    [[nodiscard]] std::vector<bool> ReachedAtOnce() const;

private:
    // Steps that lead to one another without passing the step that started them.
    struct Branch
    {
        // How many times it is worked through: once for each entity of the lists it is in.
        std::size_t Times = 1;
    };

    bool CheckWires(std::vector<std::string>& errors);
    bool CheckWire(const LogicStepDesc& from, const std::string& to, std::vector<std::string>& errors) const;
    void Enter(std::size_t step, std::size_t branch, std::vector<std::string>& errors);
    bool CheckReached(std::vector<std::string>& errors) const;
    bool CheckEveryLoopWaits(std::vector<std::string>& errors) const;

    [[nodiscard]] std::vector<std::size_t> Starts() const;
    [[nodiscard]] LogicGraphMeasure GraphRunBy(std::size_t step) const;
    [[nodiscard]] std::size_t MostInList(const LogicStepDesc& step) const;
    // Fills Passing, the steps of an inner branch before the step that joins it.
    void FindPassing();
    // The flow can go on from it in the tick it comes to it, going by the branches it joins.
    [[nodiscard]] bool CanPassAtOnce(std::size_t step) const;
    // A flow that starts at `head` can end in the same tick.
    [[nodiscard]] bool EndsAtOnce(std::size_t head) const;
    // Every wire into a branch, and those of `onward`: with Passing, the ones a flow can take without waiting.
    [[nodiscard]] std::vector<std::vector<std::size_t>> InsideAnd(
        const std::vector<std::vector<std::size_t>>& onward) const;
    [[nodiscard]] std::size_t LongestRunFrom(std::size_t start) const;
    [[nodiscard]] std::size_t FlowsFrom(std::size_t head) const;
    [[nodiscard]] std::size_t FlowsAt(std::size_t step) const;

    const LogicGraphDesc& Graph;
    const LogicStateDesc& State;
    const LogicGraphsWithin& Within;
    // For each flow step, those its own flow goes on to, and those it starts flows at.
    std::vector<std::vector<std::size_t>> Onward;
    std::vector<std::vector<std::size_t>> Inside;
    std::vector<Branch> Branches;
    // Which branch each flow step is in, once one leads to it.
    std::vector<std::optional<std::size_t>> BranchOf;
    // The steps a flow can go on from in the tick it comes to them, and Onward for those alone.
    std::vector<bool> Passes;
    std::vector<std::vector<std::size_t>> Passing;
};
