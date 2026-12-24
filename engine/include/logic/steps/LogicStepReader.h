#pragma once

#include <authored/AuthoredDescReading.h>
#include <logic/steps/LogicStepDesc.h>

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
// command stops on failure. The steps are named "command 1", "command 1 full 1".
bool ReadLogicCommands(const JsonValue* authored, std::vector<LogicStepDesc>& out, const AuthoredDescReading& reading);
