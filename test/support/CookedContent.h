#pragma once

#include <assets/cook/ContentManifestCook.h>
#include <assets/cook/ImportOnDemand.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>

#include <filesystem>
#include <string>

// Lists a root's content as it stands and mounts it, for a test that cooks its sources itself or has none.
inline void ListAndMount(const std::filesystem::path& root, RuntimeAssets& assets, LoggingProvider& logging)
{
    (void)RefreshContentManifest(root, logging.GetLogger<RuntimeAssets>());
    (void)MountContentRoot(ResolveContentRoot(root), assets);
}

// What a game started now would find in a root, which is what its manifest lists.
[[nodiscard]] inline AssetRegistry MountedByAGame(const std::filesystem::path& root, LoggingProvider& logging)
{
    AssetRegistry game(logging);
    (void)MountContentRoot(ResolveContentRoot(root), game, BuiltinAssetKindRegistry(), logging);
    return game;
}

// Cooks a root's sources and mounts it, as Kyusu does. False when a source did not import.
inline bool ImportAndMount(const std::string& root, const AssetImporterRegistry& importers, AssetRegistry& registry,
                           LoggingProvider& logging, ImportOnDemandStats* stats = nullptr)
{
    const bool imported = ImportAssetsOnDemand(root, importers, logging, stats);
    (void)MountContentRoot(ResolveContentRoot(root), registry, BuiltinAssetKindRegistry(), logging);
    return imported;
}
