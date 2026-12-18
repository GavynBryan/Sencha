#pragma once

#include <core/console/ConsoleTypes.h>

#include <string_view>

class Logger;

// What an operator typed and was told, logged under this category whatever the log level.
inline constexpr std::string_view kConsoleLogCategory = "Console";

// An empty input logs only the result, as for a startup script.
void LogConsoleExchange(const Logger& log, std::string_view input, const ConsoleResult& result);
