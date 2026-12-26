#pragma once

#include "CoverageMesh.h"

#include <math/Vec.h>

// Radians clockwise from straight up. `Inset` pulls every edge in by that many
// pixels, the flanks parallel to themselves: what a stroke inside the edge
// leaves for the fill.
struct SectorShape
{
    Vec2d Center = {};
    float Outer = 0.0f;
    float Inner = 0.0f;
    float Start = 0.0f;
    float Sweep = 0.0f;
    float Inset = 0.0f;
};

// Nothing is appended when the inset leaves no shape.
void AppendSectorMesh(const SectorShape& shape, float feather, CoverageMesh& mesh);
