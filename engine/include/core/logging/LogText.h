#pragma once

#include <core/logging/LogRecord.h>

#include <string>
#include <string_view>

// `text` with nothing left in it that can steer a terminal or pass for a line of
// its own: control characters and malformed UTF-8 are spelled out, and every
// line after the first is indented.
[[nodiscard]] std::string EscapeLogText(std::string_view text);

// "[YYYY-MM-DD HH:MM:SS.mmm] [LEVEL] Category: message\n", escaped.
[[nodiscard]] std::string FormatLogLine(const LogRecord& record);
