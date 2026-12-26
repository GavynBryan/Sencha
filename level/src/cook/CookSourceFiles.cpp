#include "CookSourceFiles.h"

#include "document/RecordedMesh.h"

#include <assets/cook/CookedCache.h>
#include <assets/material/MaterialLoader.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>

#include <utility>

CookSourceFiles::CookSourceFiles(std::filesystem::path assetsRoot, LoggingProvider& logging)
    : AssetsRoot(std::move(assetsRoot)), Sources(AssetsRoot), Logging(logging)
{
}

std::filesystem::path CookSourceFiles::FileOf(std::string_view assetPath) const
{
    const std::string relative(ContentRelativePath(assetPath));
    const std::filesystem::path authored = Sources.Find(relative);
    return authored.empty() ? Sources.Find(CookedFilePath(relative)) : authored;
}

std::shared_ptr<const MeshGeometry> CookSourceFiles::FindMesh(const AssetRegistry& registry,
                                                              std::string_view assetPath)
{
    const auto [at, added] = Meshes.try_emplace(std::string(assetPath));
    if (!added)
        return at->second;
    auto geometry = std::make_shared<MeshGeometry>();
    std::string error;
    if (ReadRecordedMesh(registry.FindByPath(assetPath), *geometry, error))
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
        && LoadMaterialFromFile(FileOf(material.Path).generic_string(), description))
        at->second = std::move(description);
    return at->second.has_value() ? &*at->second : nullptr;
}

bool CookSourceFiles::IsDecal(const AssetRef& material)
{
    const MaterialDescription* description = FindMaterial(material);
    return description != nullptr && description->AlphaMode == MaterialAlphaMode::Decal;
}
