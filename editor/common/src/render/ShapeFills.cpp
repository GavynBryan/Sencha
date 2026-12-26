#include "render/ShapeFills.h"

#include <array>
#include <cmath>
#include <numbers>

namespace
{
constexpr int kAround = 20;
constexpr int kCapRings = 4;
constexpr int kMouthRings = 16;
constexpr float kFullTurn = 2.0f * std::numbers::pi_v<float>;
// What is left of the colour where a surface faces the eye squarely.
constexpr float kFacing = 0.45f;

struct Triangles
{
    std::vector<ColoredVertex>& Out;
    Vec3d Eye;
    Vec4 Colour;

    // `outward` need not be unit length.
    void Append(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& outward) const
    {
        const Vec3d toEye = Eye - a;
        const float facing = outward.Dot(toEye) / (outward.Magnitude() * toEye.Magnitude());
        if (!(facing > 0.0f))
            return;
        Vec4 shaded = Colour;
        shaded.W *= 1.0f - (1.0f - kFacing) * facing;
        for (const Vec3d& corner : { a, b, c })
            Out.push_back({ corner, shaded });
    }
};
} // namespace

void AppendCapsuleFill(std::vector<ColoredVertex>& triangles, const Vec3d& centre, const Quatf& turn, float radius,
                       float halfHeight, const Vec3d& eye, const Vec4& colour)
{
    const Triangles surface{ triangles, eye, colour };
    // The lower cap's rings, then the upper's: the wall is what lies between the two at the equator.
    const auto normal = [](int ring, int step) {
        const bool upper = ring > kCapRings;
        const float latitude = static_cast<float>(upper ? ring - kCapRings - 1 : ring - kCapRings) * kFullTurn * 0.25f
                             / static_cast<float>(kCapRings);
        const float around = kFullTurn * static_cast<float>(step) / static_cast<float>(kAround);
        return Vec3d(std::cos(latitude) * std::cos(around), std::sin(latitude), std::cos(latitude) * std::sin(around));
    };
    const auto point = [&](int ring, int step) {
        const Vec3d cap(0.0f, ring > kCapRings ? halfHeight : -halfHeight, 0.0f);
        return centre + turn.RotateVector(cap + normal(ring, step) * radius);
    };
    for (int ring = 0; ring < 2 * kCapRings + 1; ++ring)
        for (int step = 0; step < kAround; ++step)
        {
            const Vec3d outward = turn.RotateVector(normal(ring, step) + normal(ring + 1, step + 1));
            surface.Append(point(ring, step), point(ring + 1, step), point(ring + 1, step + 1), outward);
            surface.Append(point(ring, step), point(ring + 1, step + 1), point(ring, step + 1), outward);
        }
}

void AppendBoxFill(std::vector<ColoredVertex>& triangles, const Vec3d& centre, const Quatf& turn, const Vec3d& half,
                   const Vec3d& eye, const Vec4& colour)
{
    const Triangles surface{ triangles, eye, colour };
    for (int axis = 0; axis < 3; ++axis)
        for (const float side : { -1.0f, 1.0f })
        {
            const int u = (axis + 1) % 3;
            const int v = (axis + 2) % 3;
            const auto corner = [&](float across, float up) {
                Vec3d at = Vec3d::Zero();
                at[axis] = side * half[axis];
                at[u] = across * half[u];
                at[v] = up * half[v];
                return centre + turn.RotateVector(at);
            };
            Vec3d outward = Vec3d::Zero();
            outward[axis] = side;
            outward = turn.RotateVector(outward);
            const std::array<Vec3d, 4> face{ corner(-1.0f, -1.0f), corner(1.0f, -1.0f), corner(1.0f, 1.0f),
                                             corner(-1.0f, 1.0f) };
            surface.Append(face[0], face[1], face[2], outward);
            surface.Append(face[0], face[2], face[3], outward);
        }
}

void AppendSectorFill(std::vector<ColoredVertex>& triangles, const WireCircle& circle, float from, float to,
                      const Vec4& colour)
{
    EmitArc(circle, from, to, kWireCircleSegments, [&](const Vec3d& a, const Vec3d& b) {
        for (const Vec3d& corner : { circle.Centre, a, b })
            triangles.push_back({ corner, colour });
    });
}

void AppendConeMouthFill(std::vector<ColoredVertex>& triangles, const WireCone& cone, const Vec4& colour)
{
    using Ring = std::array<ColoredVertex, kWireConeSegments + 1>;
    const auto ringAt = [&](int ring) {
        const float share = static_cast<float>(ring) / static_cast<float>(kMouthRings);
        Ring corners;
        for (int around = 0; around <= kWireConeSegments; ++around)
        {
            const float round = kFullTurn * static_cast<float>(around) / static_cast<float>(kWireConeSegments);
            const Vec2d rim = HalfSinesOf(LeanOnRim(cone.Limit, round));
            corners[static_cast<std::size_t>(around)] = { cone.At(LeanAtHalfSines(rim * share)), colour };
        }
        return corners;
    };
    Ring inner = ringAt(0);
    for (int ring = 1; ring <= kMouthRings; ++ring)
    {
        const Ring outer = ringAt(ring);
        for (std::size_t at = 0; at + 1 < outer.size(); ++at)
            triangles.insert(triangles.end(), { inner[at], outer[at], outer[at + 1], inner[at], outer[at + 1], inner[at + 1] });
        inner = outer;
    }
}
