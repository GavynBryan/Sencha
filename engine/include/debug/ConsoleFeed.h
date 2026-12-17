#pragma once

#include <core/console/ConsoleTypes.h>
#include <core/containers/BoundedRing.h>
#include <core/logging/LogLevel.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>

class LogHistory;

// What a console shows: log lines and command output in the order they happened,
// the newest kCapacity of them.
class ConsoleFeed
{
public:
    static constexpr std::size_t kCapacity = 1024;

    struct LogLine
    {
        LogLevel Level = LogLevel::Info;
        std::string Category;
    };

    struct Line
    {
        // Where it came from: the logger, or a command's own output.
        std::variant<LogLine, ConsoleOutputSeverity> Source;
        std::string Text;
    };

    ConsoleFeed();

    // Takes what the history has logged since the last pull.
    void Pull(const LogHistory& history);
    void Append(std::span<const ConsoleOutputEntry> output);
    void AppendInput(std::string_view line);
    void Clear() { Lines.Clear(); }

    template <typename F>
    void ForEach(F&& visit) const
    {
        Lines.ForEach(std::forward<F>(visit));
    }

private:
    BoundedRing<Line> Lines;
    std::uint64_t LastSequence = 0;
};
