#pragma once

#include <assets/cook/SourceRoots.h>
#include <assets/material/MaterialFormat.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <core/assets/AssetRef.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

class AssetRegistry;
class LoggingProvider;

// The meshes and materials a cook reads, each read once: a mesh from the file its asset record names, a material
// from the content root or the engine's. One table serves a whole cook, every zone of a world included.
// Owner thread only.
class CookSourceFiles
{
public:
    CookSourceFiles(std::filesystem::path assetsRoot, LoggingProvider& logging);

    [[nodiscard]] const std::filesystem::path& Root() const { return AssetsRoot; }

    // Null for one that cannot be read, which is logged.
    [[nodiscard]] std::shared_ptr<const MeshGeometry> FindMesh(const AssetRegistry& registry,
                                                               std::string_view assetPath);

    // Null for one that cannot be read.
    [[nodiscard]] const MaterialDescription* FindMaterial(const AssetRef& material);

    [[nodiscard]] bool IsDecal(const AssetRef& material);

private:
    // The authored file, the content root's before the engine's; else the cooked one, in the same order; else empty.
    [[nodiscard]] std::filesystem::path FileOf(std::string_view assetPath) const;

    std::filesystem::path AssetsRoot;
    SourceRoots Sources;
    LoggingProvider& Logging;
    std::unordered_map<std::string, std::shared_ptr<const MeshGeometry>> Meshes;
    std::unordered_map<std::string, std::optional<MaterialDescription>> Materials;
};
