#pragma once

#include <math/Mat.h>
#include <math/Vec.h>

// Binding 1 of the mesh vertex input: one entry per drawn instance, written
// into per-frame scratch by BindInstanceStream.
struct MeshInstanceData
{
    Mat4 World;
    // Remaps the mesh's lightmap UVs into its atlas rect (uv * xy + zw);
    // identity for cooked cells, whose UVs are absolute atlas coordinates.
    Vec4 LightmapScaleBias;
};
