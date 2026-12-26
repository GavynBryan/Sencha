#pragma once

#include <math/Vec.h>

#include <cstddef>
#include <cstdint>
#include <vector>

struct MeshGeometry;

struct SurfacePoint
{
    Vec3d Position;
    std::uint32_t Vertex = 0; // the corner of its triangle it is nearest to
};

// Points spread evenly over a mesh's surface, however densely its parts are modelled: about `count`, the same ones
// every time. None for a mesh without area.
[[nodiscard]] std::vector<SurfacePoint> EvenSurfacePoints(const MeshGeometry& mesh, std::size_t count);
