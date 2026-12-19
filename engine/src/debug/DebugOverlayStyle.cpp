#include <debug/DebugOverlayStyle.h>

#include <debug/DebugOverlayColors.h>

#include <imgui.h>

namespace
{
// The height ImGui's built-in bitmap font is drawn for.
constexpr float kFontHeight = 13.0f;

void AddFont(float unit)
{
	ImFontConfig config;
	config.SizePixels = kFontHeight * unit;
	config.OversampleH = 1;
	config.OversampleV = 1;
	config.PixelSnapH = true;
	ImGui::GetIO().Fonts->AddFontDefault(&config);
}

ImGuiStyle SizesAtScaleOne()
{
	ImGuiStyle style;
	style.WindowPadding = { 12.0f, 10.0f };
	style.FramePadding = { 6.0f, 4.0f };
	style.ItemSpacing = { 8.0f, 4.0f };
	style.ItemInnerSpacing = { 6.0f, 4.0f };
	style.CellPadding = { 4.0f, 1.0f };
	style.IndentSpacing = 16.0f;
	style.ScrollbarSize = 12.0f;
	style.ScrollbarRounding = 0.0f;
	style.TabRounding = 0.0f;
	style.GrabMinSize = 14.0f;
	style.SeparatorTextPadding = { 0.0f, 4.0f };
	// On the right, so that a title stands in the same place in a window without buttons.
	style.WindowMenuButtonPosition = ImGuiDir_Right;
	return style;
}

// ImGuiStyle::ScaleAllSizes leaves border sizes alone.
void SetBorderSizes(ImGuiStyle& style, float unit)
{
	// Room for the metal frame that DebugWindowFrame draws. ImGui centres a border on
	// the window's edge, so half of this is inside it.
	style.WindowBorderSize = 10.0f * unit;
	style.SeparatorTextBorderSize = unit;
	// ImGui draws these as lines, which are sharp only one pixel wide.
	style.ChildBorderSize = 1.0f;
	style.PopupBorderSize = 1.0f;
	style.FrameBorderSize = 1.0f;
}

void SetSurfaceColors(ImGuiStyle& style)
{
	style.Colors[ImGuiCol_Text] = DebugColors::Text;
	style.Colors[ImGuiCol_TextDisabled] = DebugColors::Dim;
	style.Colors[ImGuiCol_TextSelectedBg] = DebugColors::WithAlpha(DebugColors::Live, 0.35f);
	style.Colors[ImGuiCol_WindowBg] = DebugColors::Glass;
	style.Colors[ImGuiCol_PopupBg] = DebugColors::Well;
	style.Colors[ImGuiCol_TitleBg] = DebugColors::Metal;
	style.Colors[ImGuiCol_TitleBgActive] = DebugColors::MetalFocused;
	style.Colors[ImGuiCol_TitleBgCollapsed] = DebugColors::Metal;
	// ImGui draws the shadow one pixel below and right of the border, so inside a frame it
	// falls above and left: a metal lip round something sunken.
	style.Colors[ImGuiCol_Border] = DebugColors::MetalHovered;
	style.Colors[ImGuiCol_BorderShadow] = DebugColors::DarkEdge;
	style.Colors[ImGuiCol_Separator] = DebugColors::Metal;
	style.Colors[ImGuiCol_SeparatorHovered] = DebugColors::Live;
	style.Colors[ImGuiCol_SeparatorActive] = DebugColors::Live;
}

void SetControlColors(ImGuiStyle& style)
{
	style.Colors[ImGuiCol_FrameBg] = DebugColors::Well;
	style.Colors[ImGuiCol_FrameBgHovered] = DebugColors::WellHovered;
	style.Colors[ImGuiCol_FrameBgActive] = DebugColors::WellPressed;
	style.Colors[ImGuiCol_CheckMark] = DebugColors::Live;
	style.Colors[ImGuiCol_Button] = DebugColors::Metal;
	style.Colors[ImGuiCol_ButtonHovered] = DebugColors::MetalHovered;
	style.Colors[ImGuiCol_ButtonActive] = DebugColors::MetalPressed;
	style.Colors[ImGuiCol_Header] = DebugColors::LiveFill;
	style.Colors[ImGuiCol_HeaderHovered] = DebugColors::WellHovered;
	style.Colors[ImGuiCol_HeaderActive] = DebugColors::WellPressed;
	style.Colors[ImGuiCol_SliderGrab] = DebugColors::LightEdge;
	style.Colors[ImGuiCol_SliderGrabActive] = DebugColors::Live;
	style.Colors[ImGuiCol_ScrollbarBg] = DebugColors::Glass;
	style.Colors[ImGuiCol_ScrollbarGrab] = DebugColors::MetalFocused;
	style.Colors[ImGuiCol_ScrollbarGrabHovered] = DebugColors::LightEdge;
	style.Colors[ImGuiCol_ScrollbarGrabActive] = DebugColors::Live;
	style.Colors[ImGuiCol_ResizeGrip] = DebugColors::MetalHovered;
	style.Colors[ImGuiCol_ResizeGripHovered] = DebugColors::Live;
	style.Colors[ImGuiCol_ResizeGripActive] = DebugColors::Live;
	style.Colors[ImGuiCol_NavCursor] = DebugColors::Live;
}

void SetPlotAndTableColors(ImGuiStyle& style)
{
	style.Colors[ImGuiCol_PlotLines] = DebugColors::Text;
	style.Colors[ImGuiCol_PlotLinesHovered] = DebugColors::Live;
	style.Colors[ImGuiCol_PlotHistogram] = DebugColors::Dim;
	style.Colors[ImGuiCol_PlotHistogramHovered] = DebugColors::Live;
	style.Colors[ImGuiCol_TableHeaderBg] = DebugColors::Metal;
	style.Colors[ImGuiCol_TableBorderStrong] = DebugColors::Metal;
	style.Colors[ImGuiCol_TableBorderLight] = DebugColors::Metal;
	style.Colors[ImGuiCol_TableRowBgAlt] = DebugColors::Well;
}
}

void ApplyDebugOverlayStyle(int scale)
{
	const float unit = static_cast<float>(scale);
	AddFont(unit);

	ImGuiStyle style = SizesAtScaleOne();
	style.ScaleAllSizes(unit);
	SetBorderSizes(style, unit);
	SetSurfaceColors(style);
	SetControlColors(style);
	SetPlotAndTableColors(style);
	ImGui::GetStyle() = style;
}

float DebugUiUnit()
{
	return ImGui::GetFontSize() / kFontHeight;
}
