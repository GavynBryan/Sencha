#pragma once

#include <string>
#include <vector>

// Flags a program takes out of its command line before the console reads the rest as
// +commands. Each call removes what it returns, so no flag depends on the order they were
// typed in, and argv keeps its closing null.

// Whether `flag` was given.
[[nodiscard]] bool TakeFlag(int& argc, char** argv, const char* flag);

// The value after each `flag`, in order. One with nothing after it is left where it is, for
// the console to refuse.
[[nodiscard]] std::vector<std::string> TakeFlagValues(int& argc, char** argv, const char* flag);
