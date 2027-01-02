#pragma once

#include <anim/AnimDiagnostic.h>

#include <cstdint>
#include <span>
#include <unordered_set>

class Logger;

void LogAnimDiagnostics(Logger& logger, std::span<const AnimDiagnostic> diagnostics);

// Logs what each binding found wrong once, however often the binding is resolved.
class AnimDiagnosticLog
{
public:
    void Report(Logger& logger, std::uint64_t generation, std::span<const AnimDiagnostic> diagnostics);

private:
    std::unordered_set<std::uint64_t> Reported;
};
