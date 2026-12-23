#pragma once

#include <assets/material/MaterialFormat.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

class LoggingProvider;

// The meshes and materials under one content root, each read from disk once. One table serves a
// whole cook, every zone of a world included. Owner thread only.
class CookSourceFiles
{
public:
    CookSourceFiles(std::filesystem::path assetsRoot, LoggingProvider& logging);

    [[nodiscard]] const std::filesystem::path& Root() const { return AssetsRoot; }

    // Null for one that cannot be read, which is logged.
    [[nodiscard]] std::shared_ptr<const MeshGeometry> FindMesh(std::string_view assetPath);

    // Null for one that cannot be read.
    [[nodiscard]] const MaterialDescription* FindMaterial(const AssetRef& material);

    [[nodiscard]] bool IsDecal(const AssetRef& material);

private:
    std::filesystem::path AssetsRoot;
    LoggingProvider& Logging;
    std::unordered_map<std::string, std::shared_ptr<const MeshGeometry>> Meshes;
    std::unordered_map<std::string, std::optional<MaterialDescription>> Materials;
};
