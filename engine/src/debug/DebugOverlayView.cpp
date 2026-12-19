#include <debug/DebugOverlayView.h>

#include <core/logging/Logger.h>
#include <debug/DebugService.h>
#include <debug/DebugWindowPlacement.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <string>
#include <utility>

namespace
{
constexpr float kScreenMargin = 8.0f;
constexpr const char* kWindowMenu = "window_menu";

// By default ImGui focuses every window that appears, so the last one drawn would
// take the focus from the console. A window that should have it is focused by name.
constexpr ImGuiWindowFlags kInteractiveWindowFlags = ImGuiWindowFlags_NoFocusOnAppearing;
constexpr ImGuiWindowFlags kPassiveWindowFlags = ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs
                                               | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;

// ImGui tells windows and widgets apart by what follows "###", so a title can
// change without ImGui taking it for a new window.
std::string ImGuiLabel(const std::string& title, const std::string& id)
{
	return title + "###" + id;
}

// The display without the toolbar and a margin. The toolbar's height is left free
// while playing too, so that a pinned window does not jump when the overlay opens.
Rect2d AreaForWindows()
{
	const ImVec2 display = ImGui::GetIO().DisplaySize;
	const float top = ImGui::GetFrameHeight() + kScreenMargin;
	return Rect2d(kScreenMargin, top, display.x - 2.0f * kScreenMargin, display.y - top - kScreenMargin);
}

void SetNextWindowRect(const Rect2d& rect, ImGuiCond when)
{
	ImGui::SetNextWindowPos({ rect.Position.X, rect.Position.Y }, when);
	ImGui::SetNextWindowSize({ rect.Size.X, rect.Size.Y }, when);
}

Rect2d CurrentWindowRect()
{
	const ImVec2 position = ImGui::GetWindowPos();
	// ImGui::GetWindowSize gives only the title bar of a collapsed window.
	const ImVec2 size = ImGui::GetCurrentWindow()->SizeFull;
	return Rect2d(position.x, position.y, size.x, size.y);
}

// ImGuiWindowFlags_NoInputs does not stop a panel that focuses its own text field,
// as the console does. A disabled field refuses the focus.
void DrawContentsWithoutInput(IDebugPanel& panel)
{
	constexpr float kNotGreyedOut = 1.0f;
	ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, kNotGreyedOut);
	ImGui::BeginDisabled();
	panel.DrawContents();
	ImGui::EndDisabled();
	ImGui::PopStyleVar();
}

void DrawPausedOrLive(bool gamePaused)
{
	const char* const readout = gamePaused ? "Paused" : "Live";
	const float width = ImGui::CalcTextSize(readout).x + ImGui::GetStyle().ItemSpacing.x;
	ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - width));
	ImGui::TextUnformatted(readout);
}
}

DebugOverlayView::DebugOverlayView(const DebugService& debug, const Logger& log)
	: Debug(debug)
	, Log(log)
{
}

void DebugOverlayView::AddPanel(std::unique_ptr<IDebugPanel> panel)
{
	const DebugWindowDesc desc = panel->Describe();
	if (std::ranges::find(PanelWindows, desc.Id, &PanelWindow::Id) != PanelWindows.end())
	{
		Log.Error("debug panel '{}' left out: another panel has the id '{}'", desc.Title, desc.Id);
		return;
	}
	WindowSet.AddWindow(desc.Id, desc.OpenByDefault);
	PanelWindow& window = PanelWindows.emplace_back();
	window.Panel = std::move(panel);
	window.Id = desc.Id;
}

void DebugOverlayView::Draw(const DebugOverlayFrame& frame)
{
	if (TakesInput(frame.Mode))
	{
		TellPanelsOfOpening();
		DrawToolbar(frame.GamePaused);
	}
	const Rect2d area = AreaForWindows();
	for (PanelWindow& window : PanelWindows)
		if (WindowSet.Shows(window.Id, frame.Mode))
			DrawWindow(window, frame.Mode, area);
}

void DebugOverlayView::TellPanelsOfOpening()
{
	if (OpeningsSeen == Debug.TimesOpened())
		return;
	OpeningsSeen = Debug.TimesOpened();
	for (const PanelWindow& window : PanelWindows)
		window.Panel->OnOverlayOpened();
}

void DebugOverlayView::DrawToolbar(bool gamePaused)
{
	if (!ImGui::BeginMainMenuBar())
		return;
	for (PanelWindow& window : PanelWindows)
		DrawToggle(window);
	DrawPausedOrLive(gamePaused);
	ImGui::EndMainMenuBar();
}

void DebugOverlayView::DrawToggle(PanelWindow& window)
{
	DebugWindowFlags& flags = WindowSet.FlagsOf(window.Id);
	std::string title = window.Panel->Describe().Title;
	if (flags.Pinned)
		title += " *";
	const bool toggled = ImGui::MenuItem(ImGuiLabel(title, window.Id).c_str(), nullptr, &flags.Open);
	if (toggled)
		window.JustOpened = flags.Open;
	if (flags.Pinned)
		ImGui::SetItemTooltip("Kept on screen while playing");
}

void DebugOverlayView::DrawWindow(PanelWindow& window, DebugOverlayMode mode, const Rect2d& area)
{
	const DebugWindowDesc desc = window.Panel->Describe();
	SetNextWindowPlacement(window, desc.DefaultSize, mode, area);
	if (window.JustOpened)
		ImGui::SetNextWindowFocus();
	window.JustOpened = false;

	const std::string label = ImGuiLabel(desc.Title, window.Id);
	if (TakesInput(mode))
	{
		// The close button clears the flag.
		bool& open = WindowSet.FlagsOf(window.Id).Open;
		const bool contentsVisible = ImGui::Begin(label.c_str(), &open, kInteractiveWindowFlags);
		if (contentsVisible)
			window.Panel->DrawContents();
		DrawWindowMenu(window);
	}
	else
	{
		const bool contentsVisible = ImGui::Begin(label.c_str(), nullptr, kPassiveWindowFlags);
		if (contentsVisible)
			DrawContentsWithoutInput(*window.Panel);
	}
	RememberRect(window, CurrentWindowRect(), area);
	ImGui::End();
}

void DebugOverlayView::RememberRect(PanelWindow& window, const Rect2d& drawn, const Rect2d& area)
{
	const bool firstDrawn = !window.Rect.has_value();
	const bool movedInSameArea = window.Area == area && window.Rect != drawn;
	if (firstDrawn || movedInSameArea)
		window.PreferredRect = drawn;
	window.Rect = drawn;
	window.Area = area;
}

void DebugOverlayView::SetNextWindowPlacement(const PanelWindow& window, Vec2d defaultSize, DebugOverlayMode mode,
                                              const Rect2d& area) const
{
	if (!window.Rect.has_value())
	{
		const Rect2d home(area.Position, defaultSize);
		SetNextWindowRect(FindDebugWindowRect(home, RectsOfOthers(window, mode), area), ImGuiCond_FirstUseEver);
	}
	else if (window.JustOpened)
		SetNextWindowRect(FindDebugWindowRect(window.PreferredRect, RectsOfOthers(window, mode), area), ImGuiCond_Always);
	else if (window.Area != area)
		SetNextWindowRect(FitInside(window.PreferredRect, area), ImGuiCond_Always);
}

void DebugOverlayView::DrawWindowMenu(const PanelWindow& window)
{
	// ImGui::BeginPopupContextWindow would miss a right click on a child window,
	// such as the console's log.
	const bool overEmptySpace = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::IsAnyItemHovered();
	if (overEmptySpace && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
		ImGui::OpenPopup(kWindowMenu);
	if (!ImGui::BeginPopup(kWindowMenu))
		return;
	ImGui::MenuItem("Keep on screen while playing", nullptr, &WindowSet.FlagsOf(window.Id).Pinned);
	ImGui::EndPopup();
}

std::vector<Rect2d> DebugOverlayView::RectsOfOthers(const PanelWindow& window, DebugOverlayMode mode) const
{
	std::vector<Rect2d> rects;
	for (const PanelWindow& other : PanelWindows)
		if (&other != &window && other.Rect.has_value() && WindowSet.Shows(other.Id, mode))
			rects.push_back(*other.Rect);
	return rects;
}
