#pragma once

#include <string>
#include <vector>

// Flags a program takes out of its command line before the console reads the rest as
// +commands. Each call removes what it returns, and argv keeps its closing null.

// Whether `flag` was given.
[[nodiscard]] bool TakeFlag(int& argc, char** argv, const char* flag);

// The value after each `flag`, in order. Another flag is not a value, so a `flag` followed by
// one, or by nothing, is left where it is.
[[nodiscard]] std::vector<std::string> TakeFlagValues(int& argc, char** argv, const char* flag);
