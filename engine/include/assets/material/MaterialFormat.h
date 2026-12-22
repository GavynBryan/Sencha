#pragma once

#include <core/assets/AssetRef.h>
#include <render/Material.h>

#include <array>
#include <string>

//=============================================================================
// MaterialDescription
//
// The authored form of a material: the .smat JSON schema as plain data.
// Texture slots are stable AssetRefs; converting them into runtime descriptor
// indices is AssetSystem's job, not the parser's.
//
// Every texture slot is optional with a defined neutral default. A description
// with no textures remains a complete material.
//=============================================================================
struct MaterialDescription
{
    // The material's own id, as its file states it; invalid when it states none
    // (docs/assets/pipeline.md, Decision A).
    AssetId Id{};

    MaterialShading Shading = MaterialShading::StandardLit;

    Vec4 BaseColorFactor = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    AssetRef BaseColorTexture;

    AssetRef NormalTexture;
    float NormalScale = 1.0f;

    AssetRef OrmTexture;
    float RoughnessFactor = 1.0f;
    float MetallicFactor = 0.0f;
    float SpecularIntensity = 0.5f;

    Vec4 EmissiveFactor = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    AssetRef EmissiveTexture;
    float EmissiveStrength = 1.0f;

    MaterialAlphaMode AlphaMode = MaterialAlphaMode::Opaque;
    float AlphaCutoff = 0.5f;
    bool DoubleSided = false;
    bool ReceiveShadows = true;
    bool CastShadows = true;

    // A gameplay tag for what it is made of, for sounds and effects to go by. A level's cook gives it to
    // what collides; nothing that draws reads it.
    std::string Surface;

    std::string Shader;
    std::array<Vec4, kMaterialShaderParamCount> ShaderParams{};
};

inline constexpr uint32_t kSmatVersion = 2;
