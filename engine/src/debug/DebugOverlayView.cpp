#include <debug/DebugOverlayView.h>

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

// Left to ImGui, each window that appears as the overlay opens would take the
// focus from the one before. The console asks for it, and so does a toggle.
constexpr ImGuiWindowFlags kOpenOverlayFlags = ImGuiWindowFlags_NoFocusOnAppearing;
constexpr ImGuiWindowFlags kPinnedWindowFlags = ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs
                                              | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;

// ImGui tells windows and widgets apart by what follows "###", so a title can
// change without ImGui taking it for a new window.
std::string ImGuiLabel(const std::string& title, const std::string& id)
{
	return title + "###" + id;
}

// The toolbar's height is left free while playing too, so that a pinned window
// does not jump when the overlay opens.
Rect2d ScreenBelowToolbar()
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

// A pinned window takes no input, but a panel can still hand the keyboard to one
// of its own fields, as the console does. A disabled field refuses it.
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

DebugOverlayView::DebugOverlayView(const DebugService& debug)
	: Debug(debug)
{
}

void DebugOverlayView::AddPanel(std::unique_ptr<IDebugPanel> panel)
{
	const DebugWindowDesc desc = panel->Describe();
	WindowSet.FlagsOf(desc.Id).Open = desc.OpenByDefault;
	PanelWindows.emplace_back().Panel = std::move(panel);
}

void DebugOverlayView::Draw(const DebugOverlayFrame& frame)
{
	if (TakesInput(frame.Mode))
	{
		TellPanelsOfOpening();
		DrawToolbar(frame.GamePaused);
	}
	const Rect2d screen = ScreenBelowToolbar();
	for (PanelWindow& window : PanelWindows)
		if (WindowSet.Shows(window.Panel->Describe().Id, frame.Mode))
			DrawWindow(window, frame.Mode, screen);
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
	const DebugWindowDesc desc = window.Panel->Describe();
	DebugWindowFlags& flags = WindowSet.FlagsOf(desc.Id);
	const std::string title = flags.Pinned ? desc.Title + " *" : desc.Title;
	if (ImGui::MenuItem(ImGuiLabel(title, desc.Id).c_str(), nullptr, &flags.Open))
		window.JustOpened = flags.Open;
	if (flags.Pinned)
		ImGui::SetItemTooltip("Kept on screen while playing");
}

void DebugOverlayView::DrawWindow(PanelWindow& window, DebugOverlayMode mode, const Rect2d& screen)
{
	const DebugWindowDesc desc = window.Panel->Describe();
	PlaceWindow(window, desc.DefaultSize, mode, screen);
	if (window.JustOpened)
		ImGui::SetNextWindowFocus();
	window.JustOpened = false;

	const std::string label = ImGuiLabel(desc.Title, desc.Id);
	if (TakesInput(mode))
	{
		// The close button clears the flag.
		if (ImGui::Begin(label.c_str(), &WindowSet.FlagsOf(desc.Id).Open, kOpenOverlayFlags))
			window.Panel->DrawContents();
		DrawWindowMenu(desc.Id);
	}
	else if (ImGui::Begin(label.c_str(), nullptr, kPinnedWindowFlags))
		DrawContentsWithoutInput(*window.Panel);
	window.Place = CurrentWindowRect();
	window.Screen = screen;
	ImGui::End();
}

void DebugOverlayView::PlaceWindow(const PanelWindow& window, Vec2d defaultSize, DebugOverlayMode mode,
                                   const Rect2d& screen) const
{
	if (!window.Place.has_value())
	{
		const Rect2d home(screen.Position, defaultSize);
		SetNextWindowRect(FindDebugWindowPlace(home, PlacesOfOthers(window, mode), screen), ImGuiCond_FirstUseEver);
	}
	else if (window.JustOpened)
		SetNextWindowRect(FindDebugWindowPlace(*window.Place, PlacesOfOthers(window, mode), screen), ImGuiCond_Always);
	else if (window.Screen != screen)
		SetNextWindowRect(FitOnScreen(*window.Place, screen), ImGuiCond_Always);
}

void DebugOverlayView::DrawWindowMenu(std::string_view id)
{
	// ImGui::BeginPopupContextWindow would miss a right click on a child window,
	// such as the console's log.
	if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)
	    && !ImGui::IsAnyItemHovered())
		ImGui::OpenPopup(kWindowMenu);
	if (!ImGui::BeginPopup(kWindowMenu))
		return;
	ImGui::MenuItem("Keep on screen while playing", nullptr, &WindowSet.FlagsOf(id).Pinned);
	ImGui::EndPopup();
}

std::vector<Rect2d> DebugOverlayView::PlacesOfOthers(const PanelWindow& window, DebugOverlayMode mode) const
{
	std::vector<Rect2d> places;
	for (const PanelWindow& other : PanelWindows)
		if (&other != &window && other.Place.has_value() && WindowSet.Shows(other.Panel->Describe().Id, mode))
			places.push_back(*other.Place);
	return places;
}
