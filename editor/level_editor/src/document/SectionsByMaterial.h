#pragma once

#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>
#include <render/SectionMaterial.h>

#include <cstddef>
#include <cstdint>
#include <span>

inline constexpr std::uint32_t kEverySection = 0xFFFFFFFFu;

// The sections of a mesh whose material `isLeftOut` does not pick, one bit each. Every one where the mesh
// names no materials.
template <typename IsLeftOutFn>
[[nodiscard]] std::uint32_t SectionsWithout(const MeshGeometry& geometry, std::span<const AssetRef> slotMaterials,
                                            const IsLeftOutFn& isLeftOut)
{
    std::uint32_t sections = kEverySection;
    if (slotMaterials.empty())
        return sections;
    for (std::size_t section = 0; section < geometry.Sections.size(); ++section)
        if (isLeftOut(slotMaterials[ResolveSectionSlot(geometry.Sections[section], slotMaterials.size())]))
            sections &= ~(1u << section);
    return sections;
}
