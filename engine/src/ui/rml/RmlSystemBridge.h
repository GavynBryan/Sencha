#pragma once

#include <RmlUi/Core/SystemInterface.h>

#include <platform/SystemCursors.h>

#include <chrono>

class UiDiagnosticLog;

// The document engine's ambient services answered with Sencha's: a presentation
// wall clock that runs while the simulation is paused, diagnostics as data, the
// clipboard and the pointer's shape (docs/ui/architecture.md §13, Diagnostics).
class RmlSystemBridge final : public Rml::SystemInterface
{
public:
    explicit RmlSystemBridge(UiDiagnosticLog& diagnostics);

    double GetElapsedTime() override;
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override;

    // The platform's clipboard, so a field copies to and pastes from the rest
    // of the desktop. Nothing happens in a process with no video subsystem.
    void SetClipboardText(const Rml::String& text) override;
    void GetClipboardText(Rml::String& text) override;

    // A document's `cursor` property, as the platform's own cursor shapes. A
    // name the platform has no shape for shows the default arrow.
    void SetMouseCursor(const Rml::String& cursorName) override;

private:
    UiDiagnosticLog& Diagnostics;
    std::chrono::steady_clock::time_point Start;
    SystemCursors Cursors;
};
