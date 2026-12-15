#pragma once

#include <cstddef>

// Allocations the program and the engine have made. Safe to read from any
// thread. On Windows this needs a Debug build, counts malloc as well, and
// cannot tell a 16-byte block from a debug container's own, so it skips those.
[[nodiscard]] std::size_t AllocationCount();
