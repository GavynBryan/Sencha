#pragma once

#include <cstddef>

// Allocations the program and the engine have made. Safe to read from any
// thread. On Windows this needs a Debug build, and counts malloc as well.
[[nodiscard]] std::size_t AllocationCount();
