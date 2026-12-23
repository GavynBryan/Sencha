#pragma once

#include <render/SectionMaterial.h>

#include <cstddef>
#include <cstdint>

inline constexpr std::uint32_t kEverySection = 0xFFFFFFFFu;

// The sections of a mesh whose material `isLeftOut` does not pick, one bit each. Every one where the mesh
// names no materials. Takes a mesh in main memory with its materials' refs, or a resident one with their handles.
template <typename Mesh, typename SlotMaterials, typename IsLeftOutFn>
[[nodiscard]] std::uint32_t SectionsWithout(const Mesh& mesh, const SlotMaterials& slotMaterials,
                                            const IsLeftOutFn& isLeftOut)
{
    std::uint32_t sections = kEverySection;
    if (slotMaterials.empty())
        return sections;
    for (std::size_t section = 0; section < mesh.Sections.size(); ++section)
        if (isLeftOut(slotMaterials[ResolveSectionSlot(mesh.Sections[section], slotMaterials.size())]))
            sections &= ~(1u << section);
    return sections;
}
