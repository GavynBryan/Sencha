#pragma once

#include <core/containers/BoundedRing.h>
#include <core/logging/LogLevel.h>

#include <cstddef>
#include <cstdint>
#include <string>

class LogHistory;

// What a console shows: the log, the console's own exchange included, the newest
// kCapacity lines of it.
class ConsoleFeed
{
public:
    static constexpr std::size_t kCapacity = 1024;

    struct Line
    {
        LogLevel Level = LogLevel::Info;
        std::string Category;
        std::string Text;
    };

    ConsoleFeed();

    // Takes what the history has logged since the last pull.
    void Pull(const LogHistory& history);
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
