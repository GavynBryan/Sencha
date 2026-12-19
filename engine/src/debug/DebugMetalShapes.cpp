#include "DebugMetalShapes.h"

#include <debug/DebugOverlayColors.h>

namespace
{
ImVec2 ToImVec2(const Vec2d& point)
{
	return ImVec2(point.X, point.Y);
}

// Where two edges meet, the one below or right covers the other.
void DrawEdges(const Rect2d& rect, float width, const ImVec4& aboveAndLeft, const ImVec4& belowAndRight)
{
	const Vec2d min = rect.Min();
	const Vec2d max = rect.Max();
	DrawSolidRect(Rect2d(min.X, min.Y, rect.Width(), width), aboveAndLeft);
	DrawSolidRect(Rect2d(min.X, min.Y, width, rect.Height()), aboveAndLeft);
	DrawSolidRect(Rect2d(min.X, max.Y - width, rect.Width(), width), belowAndRight);
	DrawSolidRect(Rect2d(max.X - width, min.Y, width, rect.Height()), belowAndRight);
}
}

void DrawSolidRect(const Rect2d& rect, const ImVec4& color)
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
	if (spacing <= 0.0f)
		return;
	const float thickness = spacing / 3.0f;
	const ImVec4 color = DebugColors::WithAlpha(DebugColors::DarkEdge, 0.30f);
	for (float y = rect.Min().Y; y + thickness <= rect.Max().Y; y += spacing)
		DrawSolidRect(Rect2d(rect.Min().X, y, rect.Width(), thickness), color);
}

void DrawCornerBrackets(const Rect2d& rect, float length, float width, const ImVec4& color)
{
	const Rect2d outer(rect.Position - Vec2d(width, width), rect.Size + Vec2d(width, width) * 2.0f);
	const Vec2d min = outer.Min();
	const Vec2d max = outer.Max();
	// Each corner has one arm that lies and one that stands.
	for (const float y : { min.Y, max.Y - width })
	{
		DrawSolidRect(Rect2d(min.X, y, length, width), color);
		DrawSolidRect(Rect2d(max.X - length, y, length, width), color);
	}
	for (const float x : { min.X, max.X - width })
	{
		DrawSolidRect(Rect2d(x, min.Y, width, length), color);
		DrawSolidRect(Rect2d(x, max.Y - length, width, length), color);
	}
}

void DrawSlantedBars(const Rect2d& rect, const ImVec4& color)
{
	// How far the top of a bar stands right of its bottom.
	const float lean = rect.Height() * 0.5f;
	const float barWidth = rect.Height() / 3.0f;
	const float barAndGap = 2.0f * barWidth;
	if (barAndGap <= 0.0f)
		return;

	const ImU32 barColor = ImGui::GetColorU32(color);
	const float top = rect.Min().Y;
	const float bottom = rect.Max().Y;
	for (float left = rect.Min().X; left + barWidth + lean <= rect.Max().X; left += barAndGap)
	{
		const ImVec2 topLeft(left + lean, top);
		const ImVec2 topRight(left + lean + barWidth, top);
		const ImVec2 bottomRight(left + barWidth, bottom);
		const ImVec2 bottomLeft(left, bottom);
		ImGui::GetWindowDrawList()->AddQuadFilled(topLeft, topRight, bottomRight, bottomLeft, barColor);
	}
}
