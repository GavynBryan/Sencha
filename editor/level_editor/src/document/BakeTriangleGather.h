#pragma once

#include <math/spatial/TriangleBvh.h>
#include <math/Mat.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>
#include <render/SectionMaterial.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

inline constexpr std::uint32_t kEverySectionOccludes = 0xFFFFFFFFu;

// The sections of a mesh light cannot pass, one bit each: a decal has no thickness of its own.
template <typename IsDecalFn>
[[nodiscard]] std::uint32_t SectionsThatOcclude(const MeshGeometry& geometry, std::span<const AssetRef> slotMaterials,
                                                const IsDecalFn& isDecal)
{
    std::uint32_t occluding = kEverySectionOccludes;
    if (slotMaterials.empty())
        return occluding;
    for (std::size_t section = 0; section < geometry.Sections.size(); ++section)
        if (isDecal(slotMaterials[ResolveSectionSlot(geometry.Sections[section], slotMaterials.size())]))
            occluding &= ~(1u << section);
    return occluding;
}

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
