#include <anim/AnimDiagnosticLog.h>

#include <core/logging/Logger.h>

void LogAnimDiagnostics(Logger& logger, std::span<const AnimDiagnostic> diagnostics)
{
    for (const AnimDiagnostic& diagnostic : diagnostics)
    {
        if (diagnostic.Severity == AnimDiagnosticSeverity::Error)
            logger.Error(FormatAnimDiagnostic(diagnostic));
        else
            logger.Warn(FormatAnimDiagnostic(diagnostic));
    }
}

void AnimDiagnosticLog::Report(Logger& logger, std::uint64_t generation, std::span<const AnimDiagnostic> diagnostics)
{
    if (!diagnostics.empty() && Reported.insert(generation).second)
        LogAnimDiagnostics(logger, diagnostics);
}
