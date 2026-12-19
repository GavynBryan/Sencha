#include <debug/DebugOverlayToolbar.h>

#include "DebugMetalShapes.h"

#include <debug/DebugOverlayColors.h>
#include <debug/DebugOverlayStyle.h>

#include <imgui.h>
#include <imgui_internal.h>

namespace
{
constexpr ImGuiWindowFlags kToolbarFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
                                         | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
constexpr const char* kPaused = "PAUSED";
constexpr const char* kLive = "LIVE";
constexpr const char* kPinnedMark = "*";

ImVec2 ToolbarPadding()
{
	return ImVec2(8.0f * DebugUiUnit(), 5.0f * DebugUiUnit());
}

Rect2d LastItemRect()
{
	const ImVec2 min = ImGui::GetItemRectMin();
	const ImVec2 size = ImGui::GetItemRectSize();
	return Rect2d(min.x, min.y, size.x, size.y);
}

void DrawLabelText(const Vec2d& at, const char* label, const ImVec4& color)
{
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::RenderText({ at.X, at.Y }, label, nullptr, true);
	ImGui::PopStyleColor();
}

float LabelWidth(const char* label)
{
	return ImGui::CalcTextSize(label, nullptr, true).x;
}

const ImVec4& ToggleFaceColor(bool open, bool hovered)
{
	if (open)
		return hovered ? DebugColors::WellHovered : DebugColors::Glass;
	return hovered ? DebugColors::MetalHovered : DebugColors::Metal;
}

const ImVec4& ToggleTextColor(bool open, bool hovered)
{
	if (open)
		return DebugColors::Live;
	return hovered ? DebugColors::Engraving : DebugColors::EngravingDim;
}

// A raised metal button while its window is closed. Open, it is pushed in and lit.
void DrawToggleFace(const Rect2d& toggle, const DebugWindowLayout& window, bool hovered)
{
	const float unit = DebugUiUnit();
	DrawSolidRect(toggle, ToggleFaceColor(window.Open, hovered));
	if (!window.Open)
	{
		DrawRaisedEdges(toggle, unit);
		return;
	}
	DrawSunkenEdges(toggle, unit);
	const float lampHeight = 2.0f * unit;
	DrawSolidRect(Rect2d(toggle.Min().X + unit, toggle.Max().Y - unit - lampHeight, toggle.Width() - 2.0f * unit, lampHeight),
	         window.Pinned ? DebugColors::Good : DebugColors::Live);
}

float EmblemWidth()
{
	return 2.0f * ImGui::GetFontSize();
}

// As high as a capital letter of a line of text whose top left corner is `textAt`.
Rect2d EmblemRect(const Vec2d& textAt)
{
	const float unit = DebugUiUnit();
	return Rect2d(textAt.X, textAt.Y + 2.0f * unit, EmblemWidth(), 9.0f * unit);
}

// An emblem and a word in a dark well that keeps its width, so that it does not jump.
float ReadoutWidth()
{
	const ImGuiStyle& style = ImGui::GetStyle();
	return EmblemWidth() + style.ItemInnerSpacing.x + LabelWidth(kPaused) + 2.0f * style.FramePadding.x;
}

void DrawReadout(const Rect2d& well, bool gamePaused)
{
	const float unit = DebugUiUnit();
	const ImVec2 padding = ImGui::GetStyle().FramePadding;
	DrawSolidRect(well, DebugColors::Glass);
	DrawSunkenEdges(well, unit);

	const Vec2d inside = well.Position + Vec2d(padding.x, padding.y);
	const Rect2d emblem = EmblemRect(inside);
	const ImVec4& color = gamePaused ? DebugColors::Warning : DebugColors::Live;
	if (gamePaused)
		DrawSlantedBars(emblem, color);
	else
		DrawSolidRect(Rect2d::FromCenterSize(emblem.Center(), Vec2d(7.0f, 7.0f) * unit), color);
	const float textLeft = EmblemWidth() + ImGui::GetStyle().ItemInnerSpacing.x;
	DrawLabelText(inside + Vec2d(textLeft, 0.0f), gamePaused ? kPaused : kLive, color);
}

// "DEBUG", with slanted bars engraved behind it.
void DrawNameplate()
{
	ImGui::AlignTextToFramePadding();
	ImGui::TextColored(DebugColors::EngravingDim, "DEBUG");
	ImGui::SameLine();
	ImGui::Dummy({ EmblemWidth(), ImGui::GetFrameHeight() });
	const Vec2d textAt = LastItemRect().Position + Vec2d(0.0f, ImGui::GetStyle().FramePadding.y);
	DrawSlantedBars(EmblemRect(textAt), DebugColors::DarkEdge);
}

// True if an item of `width` still fits behind the last one.
bool FitsInRow(float width, float rowRight)
{
	return ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= rowRight;
}
}

void DebugOverlayToolbar::Begin(bool gamePaused)
{
	const float displayWidth = ImGui::GetIO().DisplaySize.x;
	const ImVec2 padding = ToolbarPadding();
	ImGui::SetNextWindowPos({ 0.0f, 0.0f });
	ImGui::SetNextWindowSize({ displayWidth, Height() });
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	// ImGui would otherwise make it higher than one row.
	ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f * DebugUiUnit(), 4.0f * DebugUiUnit()));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, DebugColors::Metal);
	ImGui::Begin("##debug_toolbar", nullptr, kToolbarFlags);

	DrawRaisedEdges(Rect2d(0.0f, 0.0f, displayWidth, Height()), DebugUiUnit());
	const Rect2d readout(displayWidth - padding.x - ReadoutWidth(), padding.y, ReadoutWidth(), ImGui::GetFrameHeight());
	DrawReadout(readout, gamePaused);
	RowRight = readout.Min().X - ImGui::GetStyle().ItemSpacing.x;

	DrawNameplate();
}

bool DebugOverlayToolbar::DrawToggle(const char* label, const DebugWindowLayout& window)
{
	const ImVec2 padding = ImGui::GetStyle().FramePadding;
	const float markGap = ImGui::GetStyle().ItemSpacing.x;
	const float markWidth = window.Pinned ? markGap + LabelWidth(kPinnedMark) : 0.0f;
	const ImVec2 size(LabelWidth(label) + markWidth + 2.0f * padding.x, ImGui::GetFrameHeight());
	// ImGui puts an item on a new row unless told otherwise.
	if (FitsInRow(size.x, RowRight))
		ImGui::SameLine();

	const bool pressed = ImGui::InvisibleButton(label, size, ImGuiButtonFlags_EnableNav);
	const bool hovered = ImGui::IsItemHovered();
	const Rect2d toggle = LastItemRect();
	DrawToggleFace(toggle, window, hovered);

	const Vec2d textAt = toggle.Position + Vec2d(padding.x, padding.y);
	DrawLabelText(textAt, label, ToggleTextColor(window.Open, hovered));
	if (window.Pinned)
		DrawLabelText(textAt + Vec2d(LabelWidth(label) + markGap, 0.0f), kPinnedMark, DebugColors::Good);
	return pressed;
}

void DebugOverlayToolbar::End()
{
	DrawnHeight = ImGui::GetItemRectMax().y + ToolbarPadding().y;
	ImGui::End();
	ImGui::PopStyleColor();
	ImGui::PopStyleVar(4);
}

float DebugOverlayToolbar::Height() const
{
	return DrawnHeight > 0.0f ? DrawnHeight : ImGui::GetFrameHeight() + 2.0f * ToolbarPadding().y;
}
