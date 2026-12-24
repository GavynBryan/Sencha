#pragma once

#include <render/Material.h>
#include <render/MaterialShaderCatalog.h>

#include <cstdint>
#include <optional>
#include <span>

class MaterialCache;
struct GpuStaticMesh;

// Whether a surface takes decals. `alphaMode` is empty for a material that cannot be read, which draws opaque.
// `shader` is null for the built-in shading; one with a vertex stage of its own may move the surface away from a
// decal cut to it, so it takes none.
[[nodiscard]] inline bool TakesDecals(std::optional<MaterialAlphaMode> alphaMode, const MaterialShaderType* shader)
{
    const bool mayMoveTheMesh = shader != nullptr && !shader->VertexSpirv.empty();
    return alphaMode.value_or(MaterialAlphaMode::Opaque) == MaterialAlphaMode::Opaque && !mayMoveTheMesh;
}

// A bit for each of the mesh's sections whose material takes decals.
[[nodiscard]] std::uint32_t SectionsThatTakeDecals(const GpuStaticMesh& mesh, std::span<const MaterialHandle> slotMaterials,
                                                   const MaterialCache& materials);
