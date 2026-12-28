#include "render/ConeFans.h"

#include "render/LineShapes.h"
#include "render/ShapeFills.h"

namespace
{
// The share of the colour's own strength a pointed fan is filled with.
constexpr float kPointedFill = 0.32f;
} // namespace

void AppendFan(std::vector<EditorLineSegment>& strokes, std::vector<ColoredVertex>& fills, const WireCircle& circle,
               float from, float to, bool filled, const Vec4& colour, float widthPx)
{
    if (filled)
        AppendSectorFill(fills, circle, from, to, { colour.X, colour.Y, colour.Z, colour.W * kPointedFill });
    AppendArc(strokes, circle, from, to, colour, widthPx);
    for (const float side : { from, to })
        strokes.push_back({ circle.Centre,
                            circle.Centre + (circle.Zero * std::cos(side) + circle.Quarter * std::sin(side)) * circle.Radius,
                            colour, widthPx });
}

void AppendConeFan(std::vector<EditorLineSegment>& strokes, std::vector<ColoredVertex>& fills, const WireCone& cone,
                   ConeWidth width, bool filled, const Vec4& colour, float widthPx)
{
    const float limit = WidthOf(cone.Limit, width);
    AppendFan(strokes, fills, FanOf(cone, width), -limit, limit, filled, colour, widthPx);
}
