#pragma once

#include <core/handle/Handle.h>
#include <core/metadata/Field.h>
#include <core/metadata/TypeSchema.h>
#include <math/Vec.h>
#include <render/MaterialShaderCatalog.h>

#include <array>
#include <cstdint>
#include <string_view>
#include <tuple>

// Versioned handle to a material owned by MaterialCache. Slot 0 is null. One
// of the engine's unified Handle<Tag> types (handle convergence); transient,
// so it carries no reflection. Scene data references materials by asset path.
using MaterialHandle = Handle<struct MaterialHandleTag>;

// Identifies the render pass a material belongs to. Used as the high bits of the sort key.
enum class ShaderPassId : uint16_t
{
    ForwardOpaque = 0,
    // Blended geometry, drawn after every opaque item, back-to-front per view.
    ForwardTransparent = 1,
    // Laid over the opaque surfaces it lies on, in the order its placement names.
    ForwardDecal = 2,
};

enum class MaterialShading : uint8_t
{
    StandardLit = 0,
    Unlit = 1,
};

// Authored alpha behavior, and the single source for which pass a material
// draws in: Blend routes to the transparent phase, Decal to the decals, Opaque and
// Mask to the forward one (Mask discards in the fragment shader rather than blending).
enum class MaterialAlphaMode : uint8_t
{
    Opaque = 0,
    Mask = 1,
    Blend = 2,
    Decal = 3,
};

//=============================================================================
// Material
//
// CPU-side material descriptor: the runtime form of the .smat material data.
// Owned and versioned by MaterialCache; accessed through MaterialHandle.
//
// Texture slots hold bindless descriptor indices. UINT32_MAX means no texture.
// Shaders substitute the slot's neutral default and apply the factors, so a
// material with no textures remains complete.
//=============================================================================
struct Material
{
    MaterialShading Shading = MaterialShading::StandardLit;

    Vec4 BaseColor = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    Vec4 EmissiveFactor = Vec4(0.0f, 0.0f, 0.0f, 0.0f);

    uint32_t BaseColorTextureIndex = UINT32_MAX;
    uint32_t NormalTextureIndex = UINT32_MAX;
    uint32_t OrmTextureIndex = UINT32_MAX;
    uint32_t EmissiveTextureIndex = UINT32_MAX;

    float NormalScale = 1.0f;
    float RoughnessFactor = 1.0f;
    float MetallicFactor = 0.0f;
    float SpecularIntensity = 0.5f;
    float EmissiveStrength = 1.0f;

    MaterialAlphaMode AlphaMode = MaterialAlphaMode::Opaque;
    float AlphaCutoff = 0.5f;
    bool DoubleSided = false;
    bool ReceiveShadows = true;
    bool CastShadows = true;

    MaterialShaderId Shader{};
    std::array<Vec4, kMaterialShaderParamCount> ShaderParams{};
};

// The roughest surface that shows anything of what is on screen: ROUGHEST_POLISHED in polished_surface.glsli.
inline constexpr float kRoughestPolished = 0.45f;

// Which pass a material draws in. Derived at the emission boundary rather than
// stored beside AlphaMode: two fields saying the same thing can disagree, and
// nothing validated them -- a Blend material carrying ForwardOpaque would have
// sorted with opaque geometry while selecting a blended pipeline.
[[nodiscard]] constexpr ShaderPassId ResolveMaterialPass(const Material& material)
{
    switch (material.AlphaMode)
    {
        case MaterialAlphaMode::Blend: return ShaderPassId::ForwardTransparent;
        case MaterialAlphaMode::Decal: return ShaderPassId::ForwardDecal;
        case MaterialAlphaMode::Opaque:
        case MaterialAlphaMode::Mask: break;
    }
    return ShaderPassId::ForwardOpaque;
}

// Whether an opaque surface of it may be smooth enough to mirror what is on screen. Neither a texture's roughness
// nor what a shader makes of the surface is known here, so with either it may.
[[nodiscard]] constexpr bool MayBePolished(const Material& material)
{
    if (ResolveMaterialPass(material) != ShaderPassId::ForwardOpaque)
        return false;
    if (material.Shader.IsValid())
        return true;
    const bool reflects = material.Shading == MaterialShading::StandardLit && material.SpecularIntensity > 0.0f;
    return reflects && (material.RoughnessFactor < kRoughestPolished || material.OrmTextureIndex != UINT32_MAX);
}

// A decal has no thickness: the surface it lies on casts for it.
[[nodiscard]] constexpr bool CastsShadow(const Material& material)
{
    return material.CastShadows && material.AlphaMode != MaterialAlphaMode::Decal;
}
