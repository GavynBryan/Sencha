#include <debug/DebugOverlayView.h>

#include "DebugWindowFrame.h"

#include <core/logging/Logger.h>
#include <debug/DebugOverlayStyle.h>
#include <debug/DebugService.h>
#include <debug/DebugWindowPlacement.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <string>
#include <utility>

namespace
{
constexpr const char* kWindowMenu = "window_menu";

// ImGui tells windows and widgets apart by what follows "###", so a title can
// change without ImGui taking it for a new window.
std::string ImGuiLabel(const std::string& title, const std::string& id)
{
	return title + "###" + id;
}

// Between windows, and between them and the edge of the display.
float WindowGap()
{
	return 8.0f * DebugUiUnit();
}

// The display below the toolbar, less a margin.
Rect2d AreaForWindows(float toolbarHeight)
{
	const ImVec2 display = ImGui::GetIO().DisplaySize;
	const float margin = WindowGap();
	const float top = toolbarHeight + margin;
	return Rect2d(margin, top, display.x - 2.0f * margin, display.y - top - margin);
}

DebugWindowSpacing SpacingOfWindows()
{
	return { .Gap = WindowGap(), .CascadeStep = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y };
}

// A layout holds rectangles as they are at debug.ui.scale 1, so that windows saved at
// one scale come out in the same proportions at another.
Rect2d AtScaleOne(const Rect2d& drawn)
{
	return Rect2d(drawn.Position / DebugUiUnit(), drawn.Size / DebugUiUnit());
}

Rect2d AtCurrentScale(const Rect2d& remembered)
{
	return Rect2d(remembered.Position * DebugUiUnit(), remembered.Size * DebugUiUnit());
}

void SetNextWindowRect(const Rect2d& rect)
{
	ImGui::SetNextWindowPos({ rect.Position.X, rect.Position.Y });
	ImGui::SetNextWindowSize({ rect.Size.X, rect.Size.Y });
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
	window.Number = static_cast<int>(PanelWindows.size());
}

void DebugOverlayView::Draw(const DebugOverlayFrame& frame)
{
	if (TakesInput(frame.Mode))
	{
		TellPanelsOfOpening();
		DrawToolbar(frame.GamePaused);
	}
	// The toolbar's height is left free while playing too, so that a pinned window does
	// not jump when the overlay opens. Until it is drawn once, that is taken as one row.
	const Rect2d area = AreaForWindows(Toolbar.Height());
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
	Toolbar.Begin(gamePaused);
	for (PanelWindow& window : PanelWindows)
		DrawToggle(window);
	Toolbar.End();
}

void DebugOverlayView::DrawToggle(PanelWindow& window)
{
	DebugWindowLayout& layout = WindowSet.LayoutOf(window.Id);
	const std::string label = ImGuiLabel(window.Panel->Describe().Title, window.Id);
	if (Toolbar.DrawToggle(label.c_str(), layout))
	{
		layout.Open = !layout.Open;
		window.JustOpened = layout.Open;
		window.DrawnRect.reset();
	}
	if (layout.Pinned)
		ImGui::SetItemTooltip("Kept on screen while playing");
}

void DebugOverlayView::DrawWindow(PanelWindow& window, DebugOverlayMode mode, const Rect2d& area)
{
	const DebugWindowDesc desc = window.Panel->Describe();
	PlaceWindow(window, desc.DefaultSize, mode, area);
	if (window.JustOpened)
		ImGui::SetNextWindowFocus();
	window.JustOpened = false;

	const std::string label = ImGuiLabel(desc.Title, window.Id);
	if (TakesInput(mode))
		DrawInteractiveWindow(window, label.c_str(), area);
	else
		DrawPassiveWindow(window, label.c_str(), area);
}

void DebugOverlayView::DrawInteractiveWindow(PanelWindow& window, const char* label, const Rect2d& area)
{
	// The close button clears this.
	bool& open = WindowSet.LayoutOf(window.Id).Open;
	if (BeginInteractiveWindow(label, window.Number, &open))
		window.Panel->DrawContents();
	DrawWindowMenu(window);
	RememberRect(window, CurrentWindowRect(), area);
	EndInteractiveWindow();
}

void DebugOverlayView::DrawPassiveWindow(PanelWindow& window, const char* label, const Rect2d& area)
{
	if (BeginPassiveWindow(label, window.Number))
		DrawContentsWithoutInput(*window.Panel);
	RememberRect(window, CurrentWindowRect(), area);
	EndPassiveWindow();
}

void DebugOverlayView::PlaceWindow(const PanelWindow& window, Vec2d defaultSize, DebugOverlayMode mode,
                                   const Rect2d& area)
{
	const std::optional<Rect2d>& remembered = WindowSet.LayoutOf(window.Id).Rect;
	const bool notDrawnYet = !window.DrawnRect.has_value();
	const bool areaChanged = window.DrawnInArea != area;
	if (!remembered.has_value())
		PlaceOpeningWindow(window, Rect2d(area.Position, defaultSize * DebugUiUnit()), mode, area);
	else if (window.JustOpened)
		PlaceOpeningWindow(window, AtCurrentScale(*remembered), mode, area);
	else if (notDrawnYet || areaChanged)
		SetNextWindowRect(FitInside(AtCurrentScale(*remembered), area));
}

void DebugOverlayView::PlaceOpeningWindow(const PanelWindow& window, const Rect2d& wanted, DebugOverlayMode mode,
                                          const Rect2d& area)
{
	const Rect2d fitted = FitInside(wanted, area);
	const Rect2d found = FindDebugWindowRect(fitted, RectsOfOthers(window, mode), area, SpacingOfWindows());
	SetNextWindowRect(found);
	// The wanted size even if the area is too small for it, so that the window grows back.
	const bool movedAside = found != fitted;
	const Rect2d remembered = movedAside ? Rect2d(found.Position, wanted.Size) : wanted;
	WindowSet.LayoutOf(window.Id).Rect = AtScaleOne(remembered);
}

void DebugOverlayView::RememberRect(PanelWindow& window, const Rect2d& drawn, const Rect2d& area)
{
	// A window also moves to fit when the area changes. That was not the person's choice.
	const bool sameArea = window.DrawnRect.has_value() && window.DrawnInArea == area;
	const bool movedByThePerson = sameArea && *window.DrawnRect != drawn;
	if (movedByThePerson)
		WindowSet.LayoutOf(window.Id).Rect = AtScaleOne(drawn);
	window.DrawnRect = drawn;
	window.DrawnInArea = area;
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
	ImGui::MenuItem("Keep on screen while playing", nullptr, &WindowSet.LayoutOf(window.Id).Pinned);
	ImGui::EndPopup();
}

std::vector<Rect2d> DebugOverlayView::RectsOfOthers(const PanelWindow& window, DebugOverlayMode mode) const
{
	std::vector<Rect2d> rects;
	for (const PanelWindow& other : PanelWindows)
		if (&other != &window && other.DrawnRect.has_value() && WindowSet.Shows(other.Id, mode))
			rects.push_back(*other.DrawnRect);
	return rects;
}
