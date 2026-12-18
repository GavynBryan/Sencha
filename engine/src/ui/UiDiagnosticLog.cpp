#include "UiDiagnosticLog.h"

UiDiagnosticLog::Scope::Scope(UiDiagnosticLog& log, Attribution attribution)
    : Log(log)
    , Previous(log.Active)
{
    Log.Active = attribution;
}

UiDiagnosticLog::Scope::~Scope()
{
    Log.Active = Previous;
}

void UiDiagnosticLog::Scope::Set(Attribution attribution)
{
    Log.Active = attribution;
}

UiDiagnosticLog::UiDiagnosticLog(Logger& log, std::size_t capacity)
    : Sink(log)
    , Ring(capacity)
{
}

void UiDiagnosticLog::Push(UiDiagnostic entry)
{
    entry.Sequence = NextSequence++;
    if (!entry.Surface.IsValid())
        entry.Surface = Active.Surface;
    if (!entry.Screen.IsValid())
        entry.Screen = Active.Screen;

    switch (entry.Severity)
    {
    case UiDiagnosticSeverity::Error:   Sink.Error(entry.Message); break;
    case UiDiagnosticSeverity::Warning: Sink.Warn(entry.Message); break;
    case UiDiagnosticSeverity::Info:
    default:                            Sink.Info(entry.Message); break;
    }

    Ring.Push(entry);
}

std::vector<UiDiagnostic> UiDiagnosticLog::Drain()
{
    std::vector<UiDiagnostic> out = Ring.Snapshot();
    Ring.Clear();
    return out;
}
