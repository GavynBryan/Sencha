#pragma once

#include <debug/ConsoleView.h>
#include <debug/IDebugPanel.h>

class ConsoleService;
class LogHistory;
class Logger;

// The debug overlay's console window.
class ConsolePanel : public IDebugPanel
{
public:
	ConsolePanel(const LogHistory& history, ConsoleService& console, const Logger& transcript);

	DebugWindowDesc Describe() const override;
	void DrawContents() override;
	void OnOverlayOpened() override;

private:
	const LogHistory& History;
	ConsoleService& Console;
	const Logger& Transcript;
	ConsoleViewState State;
	bool TakesFocusWhenDrawn = false;
};
