#pragma once

#include "render/EditorLineSegment.h"

#include <math/geometry/3d/WireShapes.h>
#include <render/ColoredVertex.h>

#include <vector>

// A flat fan from the middle of `circle`, round it from `from` to `to` in radians: its edges, and its face if `filled`.
void AppendFan(std::vector<EditorLineSegment>& strokes, std::vector<ColoredVertex>& fills, const WireCircle& circle,
               float from, float to, bool filled, const Vec4& colour, float widthPx);
// One of the two fans a cone is drawn as: from its limit one way to its limit the other, in the plane it leans in.
void AppendConeFan(std::vector<EditorLineSegment>& strokes, std::vector<ColoredVertex>& fills, const WireCone& cone,
                   ConeWidth width, bool filled, const Vec4& colour, float widthPx);
