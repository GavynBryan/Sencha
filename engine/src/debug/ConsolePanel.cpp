#include <debug/ConsolePanel.h>

#include <imgui.h>

ConsolePanel::ConsolePanel(const LogHistory& history, ConsoleService& console)
	: History(history)
	, Console(console)
{
}

void ConsolePanel::Draw()
{
	ImGui::SetNextWindowSize(ImVec2(700, 400), ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Console"))
		DrawConsoleView(History, Console, State);
	ImGui::End();
}
