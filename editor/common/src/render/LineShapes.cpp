#include "render/LineShapes.h"

#include <debug/DebugLines.h>
#include <math/geometry/3d/AabbCorners.h>

#include <cmath>

namespace
{
auto AppendTo(std::vector<EditorLineSegment>& segments, const Vec4& color, float widthPx)
{
    return [&segments, color, widthPx](const Vec3d& from, const Vec3d& to) {
        segments.push_back({ from, to, color, widthPx });
    };
}
}

void AppendBoxEdges(std::vector<EditorLineSegment>& segments, const Aabb3d& box, const Vec4& color, float widthPx)
{
    EmitEdgesBetween(CornersOf(box), AppendTo(segments, color, widthPx));
}

void AppendBoxEdges(std::vector<EditorLineSegment>& segments, const Vec3d& centre, const Quatf& turn, const Vec3d& half,
                    const Vec4& color, float widthPx)
{
    EmitBoxEdges(centre, turn, half, AppendTo(segments, color, widthPx));
}

void AppendArc(std::vector<EditorLineSegment>& segments, const WireCircle& circle, float from, float to,
               const Vec4& color, float widthPx, int segmentsPerTurn)
{
    EmitArc(circle, from, to, segmentsPerTurn, AppendTo(segments, color, widthPx));
}

void AppendConeEdges(std::vector<EditorLineSegment>& segments, const WireCone& cone, const Vec4& color, float widthPx)
{
    EmitConeRim(cone, AppendTo(segments, color, widthPx));
    for (const float quarter : { 0.0f, 1.0f, 2.0f, 3.0f })
        segments.push_back({ cone.Apex, cone.At(LeanOnRim(cone.Limit, quarter * 0.5f * std::numbers::pi_v<float>)), color,
                             widthPx });
}

void AppendCapsuleEdges(std::vector<EditorLineSegment>& segments, const Vec3d& centre, const Quatf& turn, float radius,
                        float halfHeight, const Vec4& color, float widthPx)
{
    EmitCapsuleEdges(centre, turn, radius, halfHeight, kWireCircleSegments, AppendTo(segments, color, widthPx));
}

void AppendFloorGrid(std::vector<EditorLineSegment>& segments, const Vec3d& centre, float halfSize, float spacing,
                     const Vec4& color, float widthPx)
{
    if (spacing <= 0.0f)
        return;
    const int lines = static_cast<int>(std::floor(halfSize / spacing));
    for (int i = -lines; i <= lines; ++i)
    {
        const float offset = static_cast<float>(i) * spacing;
        segments.push_back({ centre + Vec3d(offset, 0.0f, -halfSize), centre + Vec3d(offset, 0.0f, halfSize), color,
                             widthPx });
        segments.push_back({ centre + Vec3d(-halfSize, 0.0f, offset), centre + Vec3d(halfSize, 0.0f, offset), color,
                             widthPx });
    }
}

void AppendDebugLines(std::vector<EditorLineSegment>& segments, std::span<const DebugLine> lines, float widthPx)
{
    for (const DebugLine& line : lines)
        segments.push_back({ line.From, line.To, line.Color, widthPx });
}
