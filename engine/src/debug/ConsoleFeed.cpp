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
            .Source = LogLine{ .Level = entry.Level, .Category = entry.Category },
            .Text = std::format("[{}] {}", entry.Category, EscapeLogText(entry.Message)),
        });
        LastSequence = entry.Sequence;
    }
}

void ConsoleFeed::Append(std::span<const ConsoleOutputEntry> output)
{
    for (const ConsoleOutputEntry& entry : output)
        Lines.Push({ .Source = entry.Severity, .Text = EscapeLogText(entry.Text) });
}

void ConsoleFeed::AppendInput(std::string_view line)
{
    Lines.Push({ .Source = ConsoleOutputSeverity::Info, .Text = std::format("> {}", line) });
}
