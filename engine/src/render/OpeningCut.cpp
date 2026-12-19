#include <render/OpeningCut.h>

#include <algorithm>
#include <cmath>
#include <limits>

float PositionRoundingMetres(const ApertureFrame& opening)
{
    constexpr float kWallCornersFarthestFromOriginMetres = 200.0f;
    constexpr float kMarginInFloatSpacings = 8.0f;
    const Vec3d& origin = opening.Origin;
    const float farthestCoordinate = std::max(
        { std::abs(origin.X), std::abs(origin.Y), std::abs(origin.Z), kWallCornersFarthestFromOriginMetres });
    const float spacing =
        std::nextafter(farthestCoordinate, std::numeric_limits<float>::infinity()) - farthestCoordinate;
    return kMarginInFloatSpacings * spacing;
}

OpeningCut MakeOpeningCut(const ApertureFrame& opening)
{
    constexpr float kHalfThicknessMetres = 0.001f;
    const float rounding = PositionRoundingMetres(opening);
    const auto with = [](const Vec3d& vector, float w) { return Vec4(vector.X, vector.Y, vector.Z, w); };
    return OpeningCut{
        .Origin = with(opening.Origin, 1.0f),
        .NormalAndHalfThickness = with(opening.Normal, kHalfThicknessMetres + rounding),
        .RightAndHalfExtent = with(opening.Right, opening.HalfExtents.X + rounding),
        .UpAndHalfExtent = with(opening.Up, opening.HalfExtents.Y + rounding),
    };
}

ApertureFrame SurfaceOverCut(const ApertureFrame& opening)
{
    const float pastTheCut = 2.0f * PositionRoundingMetres(opening);
    ApertureFrame surface = opening;
    surface.HalfExtents += Vec2d(pastTheCut, pastTheCut);
    return surface;
}
