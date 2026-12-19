#include "DebugMetalShapes.h"

#include <debug/DebugOverlayColors.h>

namespace
{
ImVec2 ToImVec2(const Vec2d& point)
{
	return ImVec2(point.X, point.Y);
}

void DrawEdges(const Rect2d& rect, float width, const ImVec4& aboveAndLeft, const ImVec4& belowAndRight)
{
	const Vec2d min = rect.Min();
	const Vec2d max = rect.Max();
	FillRect(Rect2d(min.X, min.Y, rect.Width(), width), aboveAndLeft);
	FillRect(Rect2d(min.X, min.Y, width, rect.Height()), aboveAndLeft);
	FillRect(Rect2d(min.X, max.Y - width, rect.Width(), width), belowAndRight);
	FillRect(Rect2d(max.X - width, min.Y, width, rect.Height()), belowAndRight);
}
}

void FillRect(const Rect2d& rect, const ImVec4& color)
{
	ImGui::GetWindowDrawList()->AddRectFilled(ToImVec2(rect.Min()), ToImVec2(rect.Max()), ImGui::GetColorU32(color));
}

void DrawRaisedEdges(const Rect2d& rect, float width)
{
	DrawEdges(rect, width, DebugColors::LightEdge, DebugColors::DarkEdge);
}

void DrawSunkenEdges(const Rect2d& rect, float width)
{
	DrawEdges(rect, width, DebugColors::DarkEdge, DebugColors::LightEdge);
}

void DrawSheen(const Rect2d& rect)
{
	const ImU32 top = ImGui::GetColorU32(DebugColors::WithAlpha(DebugColors::LightEdge, 0.25f));
	const ImU32 bottom = ImGui::GetColorU32(DebugColors::WithAlpha(DebugColors::LightEdge, 0.0f));
	ImGui::GetWindowDrawList()->AddRectFilledMultiColor(ToImVec2(rect.Min()), ToImVec2(rect.Max()), top, top, bottom,
	                                                    bottom);
}

void DrawScanlines(const Rect2d& rect, float spacing)
{
	const float thickness = spacing / 3.0f;
	const ImVec4 color = DebugColors::WithAlpha(DebugColors::DarkEdge, 0.30f);
	for (float y = rect.Min().Y; y + thickness <= rect.Max().Y; y += spacing)
		FillRect(Rect2d(rect.Min().X, y, rect.Width(), thickness), color);
}

void DrawCornerBrackets(const Rect2d& rect, float length, float width, const ImVec4& color)
{
	const Rect2d outer(rect.Position - Vec2d(width, width), rect.Size + Vec2d(width, width) * 2.0f);
	for (const float x : { outer.Min().X, outer.Max().X - length })
		for (const float y : { outer.Min().Y, outer.Max().Y - width })
			FillRect(Rect2d(x, y, length, width), color);
	for (const float x : { outer.Min().X, outer.Max().X - width })
		for (const float y : { outer.Min().Y, outer.Max().Y - length })
			FillRect(Rect2d(x, y, width, length), color);
}

void DrawSlantedBars(const Rect2d& rect, const ImVec4& color)
{
	const float slant = rect.Height() * 0.5f;
	const float barWidth = rect.Height() / 3.0f;
	const ImU32 barColor = ImGui::GetColorU32(color);
	const float top = rect.Min().Y;
	const float bottom = rect.Max().Y;
	for (float left = rect.Min().X; left + slant + barWidth <= rect.Max().X; left += 2.0f * barWidth)
		ImGui::GetWindowDrawList()->AddQuadFilled({ left + slant, top }, { left + slant + barWidth, top },
		                                          { left + barWidth, bottom }, { left, bottom }, barColor);
}
