#include <debug/ConsolePanel.h>

#include <imgui.h>

ConsolePanel::ConsolePanel(const LogHistory& history, ConsoleService& console, const Logger& transcript)
	: History(history)
	, Console(console)
	, Transcript(transcript)
{
}

void ConsolePanel::Draw()
{
	ImGui::SetNextWindowSize(ImVec2(700, 400), ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Console"))
		DrawConsoleView(History, Console, Transcript, State);
	ImGui::End();
}
