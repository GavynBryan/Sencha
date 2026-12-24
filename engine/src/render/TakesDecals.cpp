#include <render/TakesDecals.h>

#include <render/MaterialCache.h>
#include <render/SectionsByMaterial.h>
#include <render/static_mesh/GpuStaticMesh.h>

std::uint32_t SectionsThatTakeDecals(const GpuStaticMesh& mesh, std::span<const MaterialHandle> slotMaterials,
                                     const MaterialCache& materials)
{
    if (mesh.Sections.empty())
        return 0;
    const std::uint32_t sectionsItHas = kEverySection >> (kMaxMeshSections - mesh.Sections.size());
    return sectionsItHas & SectionsWithout(mesh, slotMaterials, [&](MaterialHandle handle) {
        const Material* material = materials.Get(handle);
        return material != nullptr
            ? !TakesDecals(material->AlphaMode, materials.Shaders().Get(material->Shader))
            : !TakesDecals(std::nullopt, nullptr);
    });
}
