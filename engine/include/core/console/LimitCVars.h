#pragma once

#include <cstdint>

class ConsoleRegistry;

// Registers a limit that may change at any time, and keeps `limit` at what it is set to. `limit` holds the standard
// value when this is called, and lives as long as the console does.
void RegisterLiveLimit(ConsoleRegistry& console, const char* name, std::uint32_t& limit, double maximum,
                       const char* help, double minimum = 0.0);
