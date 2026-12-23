#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Triangle3d.h>

#include <utility>
#include <vector>

// An axis-aligned box as 12 triangles. Outward winding (counter-clockwise
// seen from outside) when facesOut; inward when not, which makes a sealed
// room whose interior sees front faces.
inline void AppendBox(std::vector<Triangle3d>& out, const Vec3d& min,
               const Vec3d& max, bool facesOut)
{
    const Vec3d corners[8] = {
        { min.X, min.Y, min.Z }, { max.X, min.Y, min.Z },
        { min.X, max.Y, min.Z }, { max.X, max.Y, min.Z },
        { min.X, min.Y, max.Z }, { max.X, min.Y, max.Z },
        { min.X, max.Y, max.Z }, { max.X, max.Y, max.Z },
    };
    // Quads with outward counter-clockwise winding.
    const int quads[6][4] = {
        { 0, 2, 3, 1 },  // -Z
        { 4, 5, 7, 6 },  // +Z
        { 0, 4, 6, 2 },  // -X
        { 1, 3, 7, 5 },  // +X
        { 0, 1, 5, 4 },  // -Y
        { 2, 6, 7, 3 },  // +Y
    };
    for (const auto& quad : quads)
    {
        int a = quad[0], b = quad[1], c = quad[2], d = quad[3];
        if (!facesOut)
            std::swap(b, d);
        out.push_back({ corners[a], corners[b], corners[c] });
        out.push_back({ corners[a], corners[c], corners[d] });
    }
}
