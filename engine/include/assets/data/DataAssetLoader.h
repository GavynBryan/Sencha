#pragma once

#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <assets/data/DataDefinitionStaging.h>
#include <core/assets/AssetCatalog.h>
#include <core/assets/AssetCommitResult.h>
#include <core/assets/AssetStager.h>
#include <core/json/JsonValue.h>
#include <core/logging/Logger.h>
#include <core/metadata/DataSchema.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class AssetSystem;
class LoggingProvider;

struct CompiledDataAsset
{
    std::string TypeName;
    uint32_t Version = 0;
    std::shared_ptr<const void> Value;
};

// The compiled value is opaque here, so a game module adds a subtype without an engine edit.
// A definition composes while it stages, from its sources' files unless given a reader.
class DataAssetLoader final : public IAssetStager
{
public:
    DataAssetLoader(LoggingProvider& logging,
                    DataAssetTypeRegistry* types,
                    DataSchemaRegistry* schemas,
                    DataAssetCache* cache);

    [[nodiscard]] AssetStaging LoadStaged(const AssetRecord& record,
                                          const AssetCatalog& catalog) override;
    // Stages an envelope already in memory, such as an editor's working copy.
    [[nodiscard]] AssetStaging StageRoot(const AssetRecord& record, const JsonValue& root,
                                         const AssetCatalog& catalog, const DataSourceReader& read = {});

    // Loads the value's declared dependencies and has the entry hold them; one
    // that cannot load and is not optional fails the commit and is named in the result.
    [[nodiscard]] AssetCommitResult<DataAssetHandle> CommitTyped(AssetStaging&& staged, AssetSystem& assets);
    [[nodiscard]] AssetReloadOutcome CommitReload(AssetStaging&& staged, AssetSystem& assets);

    // Refuses a value that declares dependencies.
    [[nodiscard]] DataAssetHandle CommitTyped(AssetStaging&& staged);
    [[nodiscard]] bool CommitReload(AssetStaging&& staged);

private:
    // The dependency it cannot do without that did not load, or empty.
    [[nodiscard]] std::string LoadDependencies(AssetStaging& staged, AssetSystem& assets,
                                               std::vector<AssetLease>& out);
    [[nodiscard]] DataAssetHandle Commit(AssetStaging&& staged, std::vector<AssetLease> dependencies);
    [[nodiscard]] bool Reload(AssetStaging&& staged, std::vector<AssetLease> dependencies);

    Logger& Log;
    DataAssetTypeRegistry* Types = nullptr;
    DataSchemaRegistry* Schemas = nullptr;
    DataAssetCache* Cache = nullptr;
    // Paths whose commit is loading its dependencies, outermost first.
    std::vector<std::string> Committing;
};
