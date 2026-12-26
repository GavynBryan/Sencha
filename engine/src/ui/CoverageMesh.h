#pragma once

#include <math/Vec.h>

#include <cstdint>
#include <span>
#include <vector>

// Triangles that antialias themselves. Coverage is one inside and falls to zero across a fringe `feather`
// pixels wide centred on every edge; scaling a colour's alpha by it needs no multisampling.
struct CoverageMesh
{
    std::vector<Vec2d> Positions;
    std::vector<float> Coverage;
    std::vector<std::uint32_t> Indices;
};

enum class OutlineSide : std::uint8_t
{
    // The shape is inside the outline.
    Edge,
    // The shape is around it, and its fringe runs into the hole.
    Hole,
};

// The fringe along a closed outline. Answers the first of its vertices at full coverage, one for each point
// in order, for the shape's own triangles to be made of.
std::uint32_t AppendOutline(std::span<const Vec2d> outline, float feather, OutlineSide side, CoverageMesh& mesh);
