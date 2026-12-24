#include "render/LineShapes.h"

#include <debug/DebugLines.h>
#include <math/geometry/3d/AabbCorners.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace
{
void AppendEdgesBetween(std::vector<EditorLineSegment>& segments, const std::array<Vec3d, 8>& corners, const Vec4& color,
                        float widthPx)
{
    for (std::size_t from = 0; from < corners.size(); ++from)
        for (const std::size_t axis : { 1u, 2u, 4u })
            if ((from & axis) == 0)
                segments.push_back({ corners[from], corners[from | axis], color, widthPx });
}
}

void AppendBoxEdges(std::vector<EditorLineSegment>& segments, const Aabb3d& box, const Vec4& color, float widthPx)
{
    AppendEdgesBetween(segments, CornersOf(box), color, widthPx);
}

void AppendBoxEdges(std::vector<EditorLineSegment>& segments, const Vec3d& centre, const Quatf& turn, const Vec3d& half,
                    const Vec4& color, float widthPx)
{
    std::array<Vec3d, 8> corners = CornersOf(Aabb3d(-half, half));
    for (Vec3d& corner : corners)
        corner = centre + turn.RotateVector(corner);
    AppendEdgesBetween(segments, corners, color, widthPx);
}

void AppendArc(std::vector<EditorLineSegment>& segments, const WireCircle& circle, float from, float to,
               const Vec4& color, float widthPx, int segmentsPerTurn)
{
    const auto at = [&](float radians) {
        return circle.Centre + (circle.Zero * std::cos(radians) + circle.Quarter * std::sin(radians)) * circle.Radius;
    };
    const float turns = (to - from) / (2.0f * std::numbers::pi_v<float>);
    const int steps = std::max(2, static_cast<int>(std::ceil(static_cast<float>(segmentsPerTurn) * turns)));
    Vec3d last = at(from);
    for (int i = 1; i <= steps; ++i)
    {
        const Vec3d next = at(from + (to - from) * static_cast<float>(i) / static_cast<float>(steps));
        segments.push_back({ last, next, color, widthPx });
        last = next;
    }
}

void AppendCapsuleEdges(std::vector<EditorLineSegment>& segments, const Vec3d& centre, const Quatf& turn, float radius,
                        float halfHeight, const Vec4& color, float widthPx)
{
    constexpr float kHalfTurn = std::numbers::pi_v<float>;
    const Vec3d x = turn.RotateVector(Vec3d(1.0f, 0.0f, 0.0f));
    const Vec3d up = turn.RotateVector(Vec3d(0.0f, 1.0f, 0.0f));
    const Vec3d z = turn.RotateVector(Vec3d(0.0f, 0.0f, 1.0f));
    const Vec3d top = centre + up * halfHeight;
    const Vec3d bottom = centre - up * halfHeight;

    AppendArc(segments, { top, x, z, radius }, 0.0f, 2.0f * kHalfTurn, color, widthPx);
    for (const Vec3d& side : { x, z })
    {
        AppendArc(segments, { top, side, up, radius }, 0.0f, kHalfTurn, color, widthPx);
        AppendArc(segments, { bottom, side, up, radius }, kHalfTurn, 2.0f * kHalfTurn, color, widthPx);
    }
    if (halfHeight <= 0.0f)
        return;
    AppendArc(segments, { bottom, x, z, radius }, 0.0f, 2.0f * kHalfTurn, color, widthPx);
    for (const Vec3d& side : { x, -x, z, -z })
        segments.push_back({ top + side * radius, bottom + side * radius, color, widthPx });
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
