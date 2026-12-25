#pragma once

#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredValueCompiler.h>
#include <logic/steps/CompiledLogicSteps.h>
#include <logic/steps/LogicStepDesc.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class AssetRegistry;
class DataAssetCache;
class World;

struct LogicStepEnvironment
{
    AuthoredValueEnvironment Values;
    const AuthoredEventRegistry* Events = nullptr;
};

// Everything `world` declares, and the assets a step may name.
[[nodiscard]] LogicStepEnvironment LogicStepEnvironmentOf(const World& world, const AssetRegistry* assets,
                                                          const DataAssetCache* dataAssets);

struct LogicGraphDesc;

// Another graph run as a step, for whoever owns the table to unfold into it.
struct LogicGraphUse
{
    std::shared_ptr<const LogicGraphDesc> Graph;
    std::string Asset;
    // The input each of its slots is read at, in the order it declares them.
    std::vector<std::uint16_t> Slots;
    // The step that runs it, and the way there.
    const LogicStepDesc* Step = nullptr;
    std::uint16_t RunBy = kNoLogicStep;
    std::string Path;
    // Which graph that step is in: the number of its use, or 0 for the table's own.
    std::uint16_t Within = 0;
    // The frame that step is in, which everything the graph keeps is in too.
    std::uint16_t Frame = 0;
};

// Steps that lead only to one another, and what they may name.
struct LogicStepBlock
{
    std::span<const LogicStepDesc> Steps;
    // What was there to read before any of them ran.
    std::span<const AuthoredName> Names;
    // The states a step may go to, in the order they are numbered.
    std::span<const std::string> States;
    // Put before each step's key: the way to the graph and state they are in.
    std::string Path;
    // Which graph they are in: the number of its use, or 0 for the table's own.
    std::uint16_t Graph = 0;
    std::uint16_t Frame = 0;
};

// Appends blocks to one table. A step that does not resolve stays, reported.
class LogicStepCompiler
{
public:
    LogicStepCompiler(const LogicStepEnvironment& environment, std::uint16_t inputs,
                      std::vector<std::string>& diagnostics);

    // Where the block's first step is in the table; the others follow it in order.
    std::uint16_t Append(const LogicStepBlock& block);

    // One more value that is read by a name, for each instance of `frame`.
    [[nodiscard]] std::uint16_t AddInput(std::uint16_t frame, LogicInputName name = {});
    // Every graph asked for so far. The first is number 1: the table's own is 0.
    [[nodiscard]] const std::vector<LogicGraphUse>& GraphsUsed() const { return Uses; }
    [[nodiscard]] AuthoredValueCompiler ValuesOver(std::span<const AuthoredName> names)
    {
        return { Env.Values, names, Table.Conditions, Diagnostics };
    }
    [[nodiscard]] std::size_t StepCount() const { return Table.Steps.size(); }
    [[nodiscard]] std::uint16_t InstancesOf(std::uint16_t frame) const { return Table.Frames[frame].Instances; }
    // Past what a table holds, its numbers mean nothing: false once it has reported so.
    [[nodiscard]] bool CheckRoom() const;
    [[nodiscard]] CompiledLogicSteps Take() { return std::move(Table); }

private:
    friend class LogicStepCompilation;

    [[nodiscard]] std::uint16_t AddFrame(std::uint16_t outer, std::size_t copies);
    // The frame each step of `block` is in.
    [[nodiscard]] std::vector<std::uint16_t> FramesOf(const LogicStepBlock& block);

    const LogicStepEnvironment& Env;
    std::vector<std::string>& Diagnostics;
    CompiledLogicSteps Table;
    std::vector<LogicGraphUse> Uses;
};

// What a kind of step compiles itself with.
class LogicStepCompilation
{
public:
    LogicStepCompilation(LogicStepCompiler& compiler, const LogicStepBlock& block, std::uint16_t first,
                         AuthoredValueCompiler& values)
        : Values(values)
        , Compiler(compiler)
        , Block(block)
        , First(first)
    {
    }

    [[nodiscard]] const LogicStepEnvironment& Environment() const { return Compiler.Env; }
    // The step of the same block with this key.
    [[nodiscard]] std::optional<std::uint16_t> StepNamed(std::string_view key, std::string_view where);
    [[nodiscard]] bool IsHold(std::uint16_t step) const;
    // Whether there is one `step` for whoever is at `from`, and not one for each entity of a list.
    [[nodiscard]] bool IsOneFor(const CompiledLogicStep& from, std::uint16_t step) const
    {
        return Compiler.Table.IsInside(from.Frame, Compiler.Table.Steps[step].Frame);
    }
    [[nodiscard]] std::optional<std::uint16_t> StateNamed(std::string_view key, std::string_view where);
    // Places for what `step` holds, one for each instance of its frame, until `until` has ended.
    [[nodiscard]] std::uint16_t AddHold(const CompiledLogicStep& step, std::uint16_t until);
    // The place `step`, which chooses, keeps.
    [[nodiscard]] std::uint16_t AddChoice(const CompiledLogicStep& step);
    // Asks for the graph `step` runs to be unfolded into the table, and answers which one it will be.
    [[nodiscard]] std::uint16_t AddGraph(LogicGraphUse use, const CompiledLogicStep& step);
    [[nodiscard]] std::uint16_t AddInput(std::uint16_t frame, LogicInputName name)
    {
        return Compiler.AddInput(frame, std::move(name));
    }

    AuthoredValueCompiler& Values;

private:
    LogicStepCompiler& Compiler;
    const LogicStepBlock& Block;
    std::uint16_t First;
};
