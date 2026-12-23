#include <math/geometry/3d/EvenDirections.h>

#include <algorithm>
#include <cmath>
#include <numbers>

// Points of a spherical Fibonacci spiral, worked out in double so that every platform gets the same.
std::vector<Vec3d> EvenDirections(std::uint32_t count)
{
    const double goldenAngle = std::numbers::pi * (3.0 - std::sqrt(5.0));
    std::vector<Vec3d> directions;
    directions.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const double height = 1.0 - 2.0 * (static_cast<double>(i) + 0.5) / static_cast<double>(count);
        const double radius = std::sqrt(std::max(0.0, 1.0 - height * height));
        const double angle = goldenAngle * static_cast<double>(i);
        directions.push_back(Vec3d(static_cast<float>(radius * std::cos(angle)), static_cast<float>(height),
                                   static_cast<float>(radius * std::sin(angle))));
    }
    return directions;
}
