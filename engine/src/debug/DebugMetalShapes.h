#pragma once

#include <math/geometry/2d/Rect2d.h>

#include <imgui.h>

// The shapes the debug overlay's metal parts are put together from. Each is drawn
// into the current window's draw list, as flat rectangles of four vertices.

void DrawSolidRect(const Rect2d& rect, const ImVec4& color);

// A line `width` wide just inside each edge of `rect`. A raised plate is light above
// and left, and dark below and right; a sunken one is the other way round.
void DrawRaisedEdges(const Rect2d& rect, float width);
void DrawSunkenEdges(const Rect2d& rect, float width);

// Light at the top of `rect`, fading to nothing at the bottom.
void DrawSheen(const Rect2d& rect);

// Thin dark lines across `rect`, like those of a picture tube. One rectangle a line,
// so for a strip and not for a whole window. `spacing` is from line to line.
void DrawScanlines(const Rect2d& rect, float spacing);

// An L just outside each corner of `rect`, with arms `length` long.
void DrawCornerBrackets(const Rect2d& rect, float length, float width, const ImVec4& color);

// Bars that lean right, side by side from the left of `rect`. Only whole bars are drawn.
void DrawSlantedBars(const Rect2d& rect, const ImVec4& color);
