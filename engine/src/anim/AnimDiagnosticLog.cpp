#include <anim/AnimDiagnosticLog.h>

#include <core/logging/Logger.h>

void AnimDiagnosticLog::Report(Logger& logger, std::uint64_t generation, std::span<const AnimDiagnostic> diagnostics)
{
    if (diagnostics.empty() || !Reported.insert(generation).second)
        return;
    for (const AnimDiagnostic& diagnostic : diagnostics)
    {
        if (diagnostic.Severity == AnimDiagnosticSeverity::Error)
            logger.Error(FormatAnimDiagnostic(diagnostic));
        else
            logger.Warn(FormatAnimDiagnostic(diagnostic));
    }
}
