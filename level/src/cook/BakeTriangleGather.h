#pragma once

#include <math/spatial/TriangleBvh.h>
#include <math/Mat.h>
#include <assets/static_mesh/MeshGeometry.h>

#include <cstddef>
#include <cstdint>
#include <vector>

// Appends the indexed triangles of `geometry`'s `sections`, transformed by `toWorld`, to `out`.
// Shared by the document cook's occlusion set and neighbor zone-halo collection
// so both occlude against the same world geometry.
inline void GatherWorldTriangles(const MeshGeometry& geometry, std::uint32_t sections, const Mat4& toWorld,
                                 std::vector<Triangle3d>& out)
{
    const auto corner = [&](std::size_t index) {
        return toWorld.TransformPoint(geometry.Vertices[geometry.Indices[index]].Position);
    };
    for (std::size_t section = 0; section < geometry.Sections.size(); ++section)
    {
        if ((sections & (1u << section)) == 0)
            continue;
        const std::size_t first = geometry.Sections[section].IndexOffset;
        const std::size_t end = first + geometry.Sections[section].IndexCount;
        for (std::size_t i = first; i + 2 < end; i += 3)
            out.push_back(Triangle3d{ corner(i), corner(i + 1), corner(i + 2) });
    }
}
