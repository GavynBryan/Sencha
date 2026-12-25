#pragma once

#include <authored/AuthoredCondition.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct LogicStepKind;

inline constexpr std::uint16_t kNoLogicStep = 0xFFFF;

// One step as one World compiled it.
struct CompiledLogicStep
{
    std::string Key;
    std::string About;
    const LogicStepKind* Kind = nullptr;
    // The kind's own form; null when the step did not resolve, and it then fails when it is reached.
    std::shared_ptr<const void> Body;
    // In its description's order; kNoLogicStep ends the flow.
    std::vector<std::uint16_t> Exits;
    // Where what it answers is kept, or nowhere.
    std::uint16_t Result = kNoAuthoredInput;
    std::uint16_t Frame = 0;
    bool StopsOnFailure = false;
    // A hold lasts until it has ended.
    bool EndsHolds = false;
};

// Steps that run once for each entity of a list, all at once, are in a frame of their
// own: everything they keep is there once for each instance. Frame 0 is the rest.
struct LogicFrame
{
    std::uint16_t Outer = 0;
    // Instances for each one of the outer frame, and in all.
    std::uint16_t Copies = 1;
    std::uint16_t Instances = 1;
};

// Where an input's value is for the first instance of its frame; the others follow it.
struct LogicInputPlace
{
    std::uint16_t Frame = 0;
    std::uint32_t First = 0;
};

// Steps in one flat table, with the conditions they ask. Every value they read or
// write by name is an input: the producer's own first, then what steps answered.
struct CompiledLogicSteps
{
    std::vector<CompiledLogicStep> Steps;
    std::vector<CompiledAuthoredCondition> Conditions;
    std::vector<LogicFrame> Frames{ {} };
    std::vector<LogicInputPlace> Inputs;
    // How many values the inputs have, over every instance of every frame.
    std::uint32_t Values = 0;
    // How many things it can hold at once.
    std::uint16_t Holds = 0;
    // How many choices keep their place.
    std::uint16_t Choices = 0;

    // The instance of `outer` that instance `instance` of `frame` is inside. `outer` is `frame` or around it.
    [[nodiscard]] std::uint16_t InstanceOf(std::uint16_t outer, std::uint16_t frame, std::uint16_t instance) const
    {
        for (; frame != outer && frame != 0; frame = Frames[frame].Outer)
            instance = static_cast<std::uint16_t>(instance / Frames[frame].Copies);
        return instance;
    }
    [[nodiscard]] bool IsInside(std::uint16_t frame, std::uint16_t outer) const
    {
        while (frame != outer && frame != 0)
            frame = Frames[frame].Outer;
        return frame == outer;
    }
    // Whether one of the two is, or is inside, the other.
    [[nodiscard]] bool OnOneLine(std::uint16_t frame, std::uint16_t instance, std::uint16_t otherFrame,
                                 std::uint16_t otherInstance) const
    {
        return Contains(frame, instance, otherFrame, otherInstance) || Contains(otherFrame, otherInstance, frame, instance);
    }
    [[nodiscard]] bool Contains(std::uint16_t outer, std::uint16_t outerInstance, std::uint16_t frame,
                                std::uint16_t instance) const
    {
        for (; frame != outer && frame != 0; frame = Frames[frame].Outer)
            instance = static_cast<std::uint16_t>(instance / Frames[frame].Copies);
        return frame == outer && instance == outerInstance;
    }
    // Where `input` is kept for whoever runs in instance `instance` of `frame`.
    [[nodiscard]] std::uint32_t PlaceOf(std::uint16_t input, std::uint16_t frame, std::uint16_t instance) const
    {
        const LogicInputPlace& place = Inputs[input];
        return place.First + InstanceOf(place.Frame, frame, instance);
    }
};
