#pragma once

#include "CoverageMesh.h"

#include <math/Vec.h>

#include <span>

// A line through points, in pixels.
struct LineShape
{
    std::span<const Vec2d> Points;
    float Width = 1.0f;
    // How long the arrow head that ends it is. Zero for none.
    float Head = 0.0f;
};

// Nothing is appended for fewer than two places.
void AppendLineMesh(const LineShape& shape, float feather, CoverageMesh& mesh);
