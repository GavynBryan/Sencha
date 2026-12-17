#pragma once

#include <debug/ConsoleView.h>
#include <debug/IDebugPanel.h>

class ConsoleService;
class LogHistory;

// The debug overlay's console window.
class ConsolePanel : public IDebugPanel
{
public:
	ConsolePanel(const LogHistory& history, ConsoleService& console);

	void Draw() override;

private:
	const LogHistory& History;
	ConsoleService& Console;
	ConsoleViewState State;
};
