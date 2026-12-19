#include <debug/ConsolePanel.h>

#include <imgui.h>

ConsolePanel::ConsolePanel(const LogHistory& history, ConsoleService& console, const Logger& transcript)
	: History(history)
	, Console(console)
	, Transcript(transcript)
{
}

DebugWindowDesc ConsolePanel::Describe() const
{
	return { .Id = "console", .Title = "Console", .DefaultSize = Vec2d(620.0f, 400.0f), .OpenByDefault = true };
}

void ConsolePanel::DrawContents()
{
	if (TakesFocusWhenDrawn)
	{
		// Focusing the input alone would leave the window behind the others.
		ImGui::SetWindowFocus();
		State.RefocusInput = true;
		TakesFocusWhenDrawn = false;
	}
	DrawConsoleView(History, Console, Transcript, State);
}

void ConsolePanel::OnOverlayOpened()
{
	TakesFocusWhenDrawn = true;
}
