#include "authoring/AffordanceStrokes.h"

#include <algorithm>
#include <cmath>
#include <numbers>

void AppendLine(ViewportAffordanceOutput& output, Vec3d a, Vec3d b,
                Vec4 color, float width)
{
    output.Lines.push_back({ a, b, color, width });
}

void AppendQuad(ViewportAffordanceOutput& output, Vec3d a, Vec3d b,
                Vec3d c, Vec3d d, Vec4 color)
{
    output.FillTriangles.push_back({ a, color });
    output.FillTriangles.push_back({ b, color });
    output.FillTriangles.push_back({ c, color });
    output.FillTriangles.push_back({ a, color });
    output.FillTriangles.push_back({ c, color });
    output.FillTriangles.push_back({ d, color });
}

void AppendArrow(ViewportAffordanceOutput& output, Vec3d from, Vec3d to,
                 Vec3d wingAxis, Vec4 color)
{
    AppendLine(output, from, to, color, 2.0f);
    Vec3d direction = to - from;
    if (direction.SqrMagnitude() <= 1.0e-8f)
        return;
    direction = direction.Normalized();
    const Vec3d base = to - direction * 0.28f;
    const Vec3d wing = wingAxis.Normalized() * 0.16f;
    AppendLine(output, to, base + wing, color, 2.0f);
    AppendLine(output, to, base - wing, color, 2.0f);
}

void AppendBox(ViewportAffordanceOutput& output, Vec3d centre, const Quatf& turn, Vec3d halfExtents, Vec4 colour)
{
    const auto corner = [&](int i) {
        return centre + turn.RotateVector({ (i & 1) ? halfExtents.X : -halfExtents.X,
                                            (i & 2) ? halfExtents.Y : -halfExtents.Y,
                                            (i & 4) ? halfExtents.Z : -halfExtents.Z });
    };
    for (int i = 0; i < 8; ++i)
        for (const int bit : { 1, 2, 4 })
            if ((i & bit) == 0)
                AppendLine(output, corner(i), corner(i | bit), colour);
}

void AppendArc(ViewportAffordanceOutput& output, Vec3d centre, Vec3d u, Vec3d v, float radius, float from,
               float to, Vec4 colour)
{
    constexpr int kSegments = 32;
    const int steps = std::max(2, static_cast<int>(std::ceil(kSegments * (to - from) / (2.0f * std::numbers::pi_v<float>))));
    Vec3d last = centre + (u * std::cos(from) + v * std::sin(from)) * radius;
    for (int i = 1; i <= steps; ++i)
    {
        const float angle = from + (to - from) * static_cast<float>(i) / static_cast<float>(steps);
        const Vec3d next = centre + (u * std::cos(angle) + v * std::sin(angle)) * radius;
        AppendLine(output, last, next, colour);
        last = next;
    }
}
