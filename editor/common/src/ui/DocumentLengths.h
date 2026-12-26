#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <span>
#include <string>

// A length as a document reads it, in whole pixels so edges land on the grid.
[[nodiscard]] inline std::string PixelLength(float pixels)
{
    return std::format("{}px", static_cast<int>(std::lround(pixels)));
}

// A fraction of the parent's length, kept within it.
[[nodiscard]] inline std::string PercentLength(double fraction)
{
    return std::format("{:.3f}%", std::clamp(fraction, 0.0, 1.0) * 100.0);
}

// Points as a `<line>` reads them.
[[nodiscard]] inline std::string LinePoints(std::span<const Vec2d> points)
{
    std::string text;
    for (const Vec2d& point : points)
        std::format_to(std::back_inserter(text), "{}{:.5g},{:.5g}", text.empty() ? "" : " ", point.X, point.Y);
    return text;
}
