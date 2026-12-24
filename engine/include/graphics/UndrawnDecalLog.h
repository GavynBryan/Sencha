#pragma once

#include <core/logging/RepeatedFailureLog.h>

#include <cstdint>

class Logger;

// Says once when frames begin to leave decals undrawn and once when they stop. One for all that a renderer draws:
// features and views that share a frame's scratch lose decals together.
class UndrawnDecalLog
{
public:
    void EndFrame(std::uint32_t undrawn, Logger& log);

private:
    RepeatedFailureLog Frames;
};
