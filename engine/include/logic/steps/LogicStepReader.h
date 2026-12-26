#pragma once

#include <authored/AuthoredDescReading.h>
#include <logic/steps/LogicStepDesc.h>
#include <logic/steps/LogicStepMember.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// How it is said which step comes after which.
enum class LogicStepSpelling : std::uint8_t
{
    // Each step has a key, and exits name one.
    Keys,
    // One after another, and exits hold commands of their own.
    Line,
};

// What a kind of step reads its members with: exits are a step's key in a graph, and
// commands of their own in a list.
class LogicStepReading : public AuthoredDescReading
{
public:
    struct CommandsAtExit
    {
        std::size_t Exit = 0;
        const JsonValue* Commands = nullptr;
    };

    LogicStepReading(const AuthoredDescReading& reading, LogicStepSpelling spelling)
        : AuthoredDescReading(reading)
        , Spelling(spelling)
    {
    }

    // Adds the exit `name`, led where `authored` says; left out, it leads where `next` does.
    bool Exit(std::string name, const JsonValue* authored, std::string_view where, LogicStepDesc& step);
    // The same for steps this one starts, and joins again.
    bool Branch(std::string name, const JsonValue* authored, std::string_view where, LogicStepDesc& step);

    // Which of its `Choices` the member is; the first when left out.
    bool Choice(const JsonValue& authored, const LogicStepMember& member, std::string_view where,
                std::size_t& out) const;

    [[nodiscard]] bool TakesKind(const LogicStepKind& kind) const;
    [[nodiscard]] const std::vector<CommandsAtExit>& Commands() const { return AtExits; }

private:
    LogicStepSpelling Spelling;
    std::vector<CommandsAtExit> AtExits;
};

// A graph's steps: each has a `key`, and its exits name the steps they lead to.
// `path` goes before each key where a problem is reported: "fight/".
bool ReadLogicSteps(const JsonValue* authored, std::string_view path, std::vector<LogicStepDesc>& out,
                    const AuthoredDescReading& reading);

// Commands in a line: each leads to the one after it, and none may wait. An exit holds
// commands of its own, run in place before the line goes on, or ends it where the
// command stops on failure.
bool ReadLogicCommands(const JsonValue* authored, std::vector<LogicStepDesc>& out, const AuthoredDescReading& reading);

// What the steps they become are called: "command 1" in the list itself, and "command 1 on_refused.full 1"
// in the list at its exit "on_refused.full".
inline constexpr std::string_view kLogicCommandList = "command";
[[nodiscard]] std::string LogicCommandKey(std::string_view list, std::size_t index);
[[nodiscard]] std::string LogicCommandListAt(std::string_view command, std::string_view exit);
