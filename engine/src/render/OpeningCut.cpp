#include <render/OpeningCut.h>

#include <algorithm>
#include <cmath>
#include <limits>

float PositionRoundingMetres(const ApertureFrame& opening)
{
    constexpr float kFloatSpacings = 8.0f;
    constexpr float kLeastReachMetres = 200.0f;
    const Vec3d& origin = opening.Origin;
    const float reach = std::max({ std::abs(origin.X), std::abs(origin.Y), std::abs(origin.Z), kLeastReachMetres });
    return kFloatSpacings * (std::nextafter(reach, std::numeric_limits<float>::infinity()) - reach);
}

OpeningCut MakeOpeningCut(const ApertureFrame& opening)
{
    constexpr float kPlaneReachMetres = 0.001f;
    const float rounding = PositionRoundingMetres(opening);
    const auto with = [](const Vec3d& vector, float w) { return Vec4(vector.X, vector.Y, vector.Z, w); };
    return OpeningCut{
        .Origin = with(opening.Origin, 1.0f),
        .NormalReach = with(opening.Normal, kPlaneReachMetres + rounding),
        .RightReach = with(opening.Right, opening.HalfExtents.X + rounding),
        .UpReach = with(opening.Up, opening.HalfExtents.Y + rounding),
    };
}

ApertureFrame SurfaceOverCut(const ApertureFrame& opening)
{
    const float pastTheCut = 2.0f * PositionRoundingMetres(opening);
    ApertureFrame surface = opening;
    surface.HalfExtents += Vec2d(pastTheCut, pastTheCut);
    return surface;
}
