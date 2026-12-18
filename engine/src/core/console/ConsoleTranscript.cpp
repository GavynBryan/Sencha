#include <core/console/ConsoleTranscript.h>

#include <core/logging/Logger.h>

#include <format>

void LogConsoleExchange(const Logger& log, std::string_view input, const ConsoleResult& result)
{
    if (!input.empty())
        log.Record(LogLevel::Info, std::format("> {}", input));
    for (const ConsoleOutputEntry& entry : result.Output)
    {
        switch (entry.Severity)
        {
        case ConsoleOutputSeverity::Error:   log.Record(LogLevel::Error, entry.Text); break;
        case ConsoleOutputSeverity::Warning: log.Record(LogLevel::Warning, entry.Text); break;
        case ConsoleOutputSeverity::Info:    log.Record(LogLevel::Info, entry.Text); break;
        }
    }
}
