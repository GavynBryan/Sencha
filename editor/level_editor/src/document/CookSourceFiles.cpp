#include "CookSourceFiles.h"

#include "DocumentCookPaths.h"

#include <assets/material/MaterialLoader.h>
#include <assets/static_mesh/MeshLoader.h>
#include <core/assets/AssetPath.h>
#include <core/logging/LoggingProvider.h>

#include <utility>

CookSourceFiles::CookSourceFiles(std::filesystem::path assetsRoot, LoggingProvider& logging)
    : AssetsRoot(std::move(assetsRoot)), Logging(logging)
{
}

std::shared_ptr<const MeshGeometry> CookSourceFiles::FindMesh(std::string_view assetPath)
{
    const auto [at, added] = Meshes.try_emplace(std::string(assetPath));
    if (!added)
        return at->second;
    auto geometry = std::make_shared<MeshGeometry>();
    std::string error;
    if (LoadMeshFromFile(CookAssetFilePath(AssetsRoot, assetPath), *geometry, &error))
        at->second = std::move(geometry);
    else
        Logging.GetLogger<CookSourceFiles>().Error("could not read mesh '{}': {}", assetPath, error);
    return at->second;
}

const MaterialDescription* CookSourceFiles::FindMaterial(const AssetRef& material)
{
    const auto [at, added] = Materials.try_emplace(material.Path);
    MaterialDescription description;
    if (added && !material.Path.empty()
        && LoadMaterialFromFile((AssetsRoot / ContentRelativePath(material.Path)).generic_string(), description))
        at->second = std::move(description);
    return at->second.has_value() ? &*at->second : nullptr;
}

bool CookSourceFiles::IsDecal(const AssetRef& material)
{
    const MaterialDescription* description = FindMaterial(material);
    return description != nullptr && description->AlphaMode == MaterialAlphaMode::Decal;
}
