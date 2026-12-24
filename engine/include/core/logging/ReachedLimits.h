#pragma once

#include <core/logging/RepeatedFailureLog.h>

#include <cstdint>
#include <span>
#include <string_view>

class Logger;

struct ReachedLimit
{
    std::uint32_t Times = 0; // this frame
    std::string_view Limit;
    std::string_view What; // happened that many times, as "particles refused"
};

// Once a frame: logs each limit when it is first reached and when it has had room again, and counts in between.
// `episodes` is the caller's to keep, one for each of `limits`. Without a logger it only counts.
void LogReachedLimits(std::span<const ReachedLimit> limits, std::span<RepeatedFailureLog> episodes, Logger* log);
