#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// The members authored logic is written with, declared once: its readers refuse any
// other, and an editor lays out a step from them without knowing its kind.

// What a member holds.
enum class LogicMemberForm : std::uint8_t
{
    // `true`, and nothing else.
    Mark,
    Toggle,
    Number,
    // One of `Choices`; the first when left out.
    Choice,
    Tag,
    // What later steps call what this one answered.
    ResultName,
    // A verb done at once.
    Verb,
    // A verb that is held.
    Lease,
    Event,
    // A graph, as a data reference.
    Graph,
    // What that graph's parameters are set to.
    GraphSettings,
    // Values for the fields of the verb, event or graph the step names.
    Fields,
    // The same, where each may be left out: what an event must carry to be heard.
    Matches,
    // A value for the variable the step names.
    Value,
    // A value that is an entity.
    Entity,
    // A value in seconds, or two to draw between.
    Seconds,
    Conditions,
    // Where the flow goes.
    Exit,
    // An exit for each reason the verb refuses for.
    RefusalExits,
    // A step, by its key.
    Step,
    // A step that holds something, by its key.
    HoldStep,
    State,
    Variable,
    ListSlot,
    // Several, each an object of the members `Each`, or one alone when that has no name.
    List,
};

struct LogicMemberChoice
{
    std::string_view Name;
    std::string_view Label;
};

struct LogicStepMember
{
    std::string_view Name{};
    LogicMemberForm Form = LogicMemberForm::Mark;
    std::string_view Label{};
    std::string_view Summary{};
    bool Needed = false;
    std::span<const LogicMemberChoice> Choices{};
    std::span<const LogicStepMember> Each{};
};

// Whether it names another step, which nothing outside a flow can.
[[nodiscard]] constexpr bool NamesLogicStep(LogicMemberForm form)
{
    return form == LogicMemberForm::Exit || form == LogicMemberForm::RefusalExits || form == LogicMemberForm::Step
        || form == LogicMemberForm::HoldStep;
}

// What a refusal's exit is written under when it stands for every reason with none of its own.
inline constexpr std::string_view kLogicAnyReason = "*";

// Where an editor draws a graph's element, [x, y]. Nothing else reads it.
inline constexpr std::string_view kLogicDrawnAt = "drawn_at";

[[nodiscard]] std::vector<std::string_view> LogicMemberNames(std::span<const LogicStepMember> members);
