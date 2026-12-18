#pragma once

#include <chrono>
#include <string>

// `time` in the machine's time zone, through a strftime format.
[[nodiscard]] std::string LocalTimeText(std::chrono::system_clock::time_point time, const char* format);
