#include "DebugWindowFrame.h"

#include "DebugMetalShapes.h"

#include <debug/DebugOverlayColors.h>
#include <debug/DebugOverlayStyle.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <cstdio>
#include <utility>

namespace
{
// By default ImGui focuses every window that appears, so the last one drawn would
// take the focus from the console. A window that should have it is focused by name.
constexpr ImGuiWindowFlags kInteractiveFlags = ImGuiWindowFlags_NoFocusOnAppearing;
constexpr ImGuiWindowFlags kPassiveFlags = ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs
                                         | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;

// The collapse button and the close button.
constexpr int kTitleButtons = 2;
constexpr float kPassiveOpacity = 0.85f;

struct WindowParts
{
	Rect2d Whole;
	Rect2d TitleStrip;
};

WindowParts CurrentWindowParts()
{
	const ImVec2 position = ImGui::GetWindowPos();
	const ImVec2 size = ImGui::GetWindowSize();
	return {
		.Whole = Rect2d(position.x, position.y, size.x, size.y),
		.TitleStrip = Rect2d(position.x, position.y, size.x, ImGui::GetFrameHeight()),
	};
}

// The metal strips around the glass, each edge lit from above and left.
void DrawMetalFrame(const WindowParts& window)
{
	const float unit = DebugUiUnit();
	// Half of the border is inside the window. See ApplyDebugOverlayStyle.
	const float thickness = ImGui::GetStyle().WindowBorderSize * 0.5f;
	const Vec2d top(0.0f, window.TitleStrip.Height());
	const Rect2d body(window.Whole.Position + top, window.Whole.Size - top);
	const Vec2d min = body.Min();
	const Vec2d max = body.Max();
	DrawSolidRect(Rect2d(min.X, min.Y, thickness, body.Height()), DebugColors::Metal);
	DrawSolidRect(Rect2d(max.X - thickness, min.Y, thickness, body.Height()), DebugColors::Metal);
	DrawSolidRect(Rect2d(min.X, max.Y - thickness, body.Width(), thickness), DebugColors::Metal);

	// The sunken edges are the innermost pixels of the metal, not the outermost of the glass.
	const float outsideEdges = thickness - unit;
	const Vec2d opening(min.X + outsideEdges, min.Y - unit);
	DrawSunkenEdges(Rect2d::FromMinMax(opening, max - Vec2d(outsideEdges, outsideEdges)), unit);
	DrawRaisedEdges(window.Whole, unit);
}

// The window's number, at the right of its title strip, left of as many `buttons`.
// Left out if it would touch the title. Follows ImGui's own title bar layout.
void DrawWindowNumber(const WindowParts& window, const char* label, int number, int buttons, const ImVec4& color)
{
	const ImGuiStyle& style = ImGui::GetStyle();
	std::array<char, 16> text{};
	std::snprintf(text.data(), text.size(), "%02d", number);
	const float width = ImGui::CalcTextSize(text.data()).x;

	const float side = style.WindowBorderSize + style.FramePadding.x;
	const float buttonsWidth = static_cast<float>(buttons) * (ImGui::GetFontSize() + style.ItemInnerSpacing.x);
	const float left = window.Whole.Max().X - side - buttonsWidth - style.ItemSpacing.x - width;
	const float titleWidth = ImGui::CalcTextSize(label, nullptr, true).x;
	const float titleRight = window.Whole.Min().X + side + titleWidth + style.ItemSpacing.x;
	if (left < titleRight)
		return;
	ImGui::GetWindowDrawList()->AddText({ left, window.Whole.Min().Y + style.FramePadding.y },
	                                    ImGui::GetColorU32(color), text.data());
}

void DecorateInteractiveWindow(const char* label, int number)
{
	const float unit = DebugUiUnit();
	const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
	const WindowParts window = CurrentWindowParts();

	if (focused)
		DrawSheen(window.TitleStrip);
	DrawScanlines(window.TitleStrip, 3.0f * unit);
	if (ImGui::IsWindowCollapsed())
		DrawRaisedEdges(window.Whole, unit);
	else
		DrawMetalFrame(window);
	DrawWindowNumber(window, label, number, kTitleButtons, focused ? DebugColors::Live : DebugColors::EngravingDim);
	if (focused)
		DrawCornerBrackets(window.Whole, 14.0f * unit, 2.0f * unit, DebugColors::Live);
}

void DecoratePassiveWindow(const char* label, int number)
{
	const float unit = DebugUiUnit();
	const WindowParts window = CurrentWindowParts();
	const Vec2d underTitle(window.TitleStrip.Min().X, window.TitleStrip.Max().Y - unit);
	DrawSolidRect(Rect2d(underTitle, Vec2d(window.TitleStrip.Width(), unit)), DebugColors::Dim);
	DrawWindowNumber(window, label, number, 0, DebugColors::Dim);
}

// Begin draws the title in the text colour, and a plain border that the metal frame
// takes the place of.
bool BeginWithEngravedTitle(const char* label, bool* open, ImGuiWindowFlags flags)
{
	ImGui::PushStyleColor(ImGuiCol_Text, DebugColors::Engraving);
	ImGui::PushStyleColor(ImGuiCol_Border, DebugColors::WithAlpha(DebugColors::DarkEdge, 0.0f));
	const bool contentsVisible = ImGui::Begin(label, open, flags);
	ImGui::PopStyleColor(2);
	return contentsVisible;
}

constexpr std::array kSurfacesOfAPassiveWindow{ ImGuiCol_WindowBg, ImGuiCol_TitleBg, ImGuiCol_TitleBgActive,
	                                            ImGuiCol_TitleBgCollapsed };
// What would cover the see-through background, and the scrollbar nobody can drag.
constexpr std::array kHiddenInAPassiveWindow{ ImGuiCol_ChildBg, ImGuiCol_FrameBg, ImGuiCol_ScrollbarBg,
	                                          ImGuiCol_ScrollbarGrab };
constexpr int kPassiveColors = static_cast<int>(kSurfacesOfAPassiveWindow.size() + kHiddenInAPassiveWindow.size());

void PushPassiveColors()
{
	for (const ImGuiCol surface : kSurfacesOfAPassiveWindow)
		ImGui::PushStyleColor(surface, DebugColors::WithAlpha(DebugColors::Glass, kPassiveOpacity));
	for (const ImGuiCol surface : kHiddenInAPassiveWindow)
		ImGui::PushStyleColor(surface, DebugColors::WithAlpha(DebugColors::Glass, 0.0f));
}

// Lets the decoration draw on and past the window's edge. ImGui otherwise clips to the
// inside.
class UnclippedDrawing
{
public:
	UnclippedDrawing() { ImGui::GetWindowDrawList()->PushClipRectFullScreen(); }
	~UnclippedDrawing() { ImGui::GetWindowDrawList()->PopClipRect(); }
	UnclippedDrawing(const UnclippedDrawing&) = delete;
	UnclippedDrawing& operator=(const UnclippedDrawing&) = delete;
};
}

bool BeginInteractiveWindow(const char* label, int number, bool* open)
{
	const bool contentsVisible = BeginWithEngravedTitle(label, open, kInteractiveFlags);
	const UnclippedDrawing unclipped;
	DecorateInteractiveWindow(label, number);
	return contentsVisible;
}

void EndInteractiveWindow()
{
	ImGui::End();
}

bool BeginPassiveWindow(const char* label, int number)
{
	PushPassiveColors();
	// No title button can be pressed, so none is drawn.
	ImGuiDir& collapseButton = ImGui::GetStyle().WindowMenuButtonPosition;
	const ImGuiDir usualPlace = std::exchange(collapseButton, ImGuiDir_None);
	const bool contentsVisible = BeginWithEngravedTitle(label, nullptr, kPassiveFlags);
	collapseButton = usualPlace;

	const UnclippedDrawing unclipped;
	DecoratePassiveWindow(label, number);
	return contentsVisible;
}

void EndPassiveWindow()
{
	ImGui::End();
	ImGui::PopStyleColor(kPassiveColors);
}
