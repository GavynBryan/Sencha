#include <math/geometry/3d/LongestAxis.h>

#include <math/Mat.h>

#include <algorithm>
#include <cmath>

namespace
{
using Spread = Mat<3, 3, float>;

float LargestOf(const Spread& spread)
{
    float largest = 0.0f;
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column)
            largest = std::max(largest, std::abs(spread.Data[row][column]));
    return largest;
}
} // namespace

Vec3d LongestAxisOf(std::span<const Vec3d> points)
{
    Vec3d mean = Vec3d::Zero();
    for (const Vec3d& point : points)
        mean += point * (1.0f / static_cast<float>(points.size()));
    Spread spread;
    for (const Vec3d& point : points)
        for (int row = 0; row < 3; ++row)
            for (int column = 0; column < 3; ++column)
                spread.Data[row][column] += (point - mean)[row] * (point - mean)[column];
    // Squared again and again, a symmetric matrix keeps only its largest direction, in every column that has any of it.
    for (int doubling = 0; doubling < 10; ++doubling)
    {
        const float largest = LargestOf(spread);
        if (largest <= 0.0f)
            return Vec3d::Up();
        spread = spread / largest;
        spread = spread * spread;
    }
    Vec3d best = Vec3d::Zero();
    for (int column = 0; column < 3; ++column)
        if (const Vec3d along(spread.Data[0][column], spread.Data[1][column], spread.Data[2][column]);
            along.SqrMagnitude() > best.SqrMagnitude())
            best = along;
    return best == Vec3d::Zero() ? Vec3d::Up() : best.Normalized();
}
