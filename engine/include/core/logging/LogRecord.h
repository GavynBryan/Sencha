#pragma once

#include <core/logging/LogLevel.h>

#include <chrono>
#include <cstdint>
#include <string_view>

// One logged message. The text is borrowed for the length of a sink's Write.
struct LogRecord
{
	std::chrono::system_clock::time_point Time;
	std::uint64_t Sequence = 0;
	LogLevel Level = LogLevel::Info;
	std::string_view Category;
	std::string_view Message;
};
