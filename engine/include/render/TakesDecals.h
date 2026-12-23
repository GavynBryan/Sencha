#pragma once

#include <render/Material.h>
#include <render/MaterialShaderCatalog.h>

#include <optional>

// Whether a surface takes decals. `alphaMode` is empty for a material that cannot be read, which draws opaque.
// `shader` is null for the built-in shading; one with a vertex stage of its own may move the surface away from a
// decal cut to it, so it takes none.
[[nodiscard]] inline bool TakesDecals(std::optional<MaterialAlphaMode> alphaMode, const MaterialShaderType* shader)
{
    const bool mayMoveTheMesh = shader != nullptr && !shader->VertexSpirv.empty();
    return alphaMode.value_or(MaterialAlphaMode::Opaque) == MaterialAlphaMode::Opaque && !mayMoveTheMesh;
}
