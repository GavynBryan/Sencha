#include <debug/ConsoleFeed.h>

#include <core/logging/LogHistory.h>
#include <core/logging/LogText.h>

#include <format>

ConsoleFeed::ConsoleFeed()
    : Lines(kCapacity)
{
}

void ConsoleFeed::Pull(const LogHistory& history)
{
    for (const LogHistory::Entry& entry : history.Since(LastSequence))
    {
        Lines.Push({
            .Level = entry.Level,
            .Category = entry.Category,
            .Text = std::format("[{}] {}", entry.Category, EscapeLogText(entry.Message)),
        });
        LastSequence = entry.Sequence;
    }
}
