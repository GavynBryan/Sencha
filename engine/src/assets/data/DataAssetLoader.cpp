#include <assets/data/DataAssetLoader.h>

#include <assets/data/DataSourceScope.h>
#include <assets/runtime/AssetSystem.h>
#include <core/assets/AssetContent.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

DataAssetLoader::DataAssetLoader(LoggingProvider& logging,
                                 DataAssetTypeRegistry* types,
                                 DataSchemaRegistry* schemas,
                                 DataAssetCache* cache)
    : Log(logging.GetLogger<DataAssetLoader>())
    , Types(types)
    , Schemas(schemas)
    , Cache(cache)
{
}

AssetStaging DataAssetLoader::LoadStaged(const AssetRecord& record, const AssetCatalog& catalog)
{
    AssetStaging staging;
    staging.Record = record;

    std::vector<std::byte> bytes;
    if (!ReadAssetBytes(record, bytes))
    {
        staging.Error = std::format("could not read data asset source for '{}'", record.Path);
        return staging;
    }

    JsonParseError jsonError;
    const std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const std::optional<JsonValue> root = JsonParse(text, &jsonError);
    if (!root.has_value())
    {
        staging.Error = std::format("'{}': data JSON parse error at {}: {}", record.Path, jsonError.Position,
                                    jsonError.Message);
        return staging;
    }
    AssetStaging staged = StageRoot(record, *root, catalog);
    if (!staged.Error.empty())
        staged.Error = std::format("'{}': {}", record.Path, staged.Error);
    return staged;
}

AssetStaging DataAssetLoader::StageRoot(const AssetRecord& record, const JsonValue& root,
                                        const AssetCatalog& catalog, const DataSourceReader& read)
{
    AssetStaging staging;
    staging.Record = record;
    if (Types == nullptr || Cache == nullptr)
    {
        staging.Error = "structured data services are not configured";
        return staging;
    }
    if (IsAbstractDataDefinition(root))
    {
        staging.Error = "it is abstract; extend or include it";
        return staging;
    }
    DataSourceScope files([&catalog](std::string_view path) {
        return ReadDataSource(catalog.Find(AssetRef{ .Path = std::string(path) }));
    });
    DataDefinitionStaging staged = StageDataDefinition(
        root, DataDefinitionContext{ .Types = *Types, .Schemas = Schemas, .Catalog = catalog,
                                     .Read = read ? read : files.Reader(), .Asset = record.Path });
    staging.Sources = std::move(staged.Sources);
    if (!staged.Ok())
    {
        staging.Error = FormatDataValidationErrors(staged.Errors);
        return staging;
    }
    CompiledDataAsset payload;
    payload.TypeName = std::move(staged.TypeName);
    payload.Version = staged.Version;
    payload.Value = std::move(staged.Value);
    staging.Dependencies = std::move(staged.Dependencies);
    staging.OptionalDependencies = std::move(staged.OptionalDependencies);
    staging.Payload = std::move(payload);
    return staging;
}

std::string DataAssetLoader::LoadDependencies(AssetStaging& staged, AssetSystem& assets,
                                              std::vector<AssetLease>& out)
{
    // A dependency still being committed further up this stack is a cycle.
    // The asynchronous preloader refuses one before anything waits on it; the
    // synchronous path would otherwise recurse until the stack ran out.
    if (std::find(Committing.begin(), Committing.end(), staged.Record.Path) != Committing.end())
    {
        Log.Error("dependency cycle through '{}'", staged.Record.Path);
        return staged.Record.Path;
    }
    Committing.push_back(staged.Record.Path);
    struct Unwind
    {
        std::vector<std::string>& Stack;
        ~Unwind() { Stack.pop_back(); }
    } unwind{ Committing };

    out.reserve(staged.Dependencies.size());
    for (const AssetRef& declared : std::vector(staged.Dependencies))
    {
        // As the registry knows it: a reference the compile could not type (a
        // verb binding's asset, before any verb says its kind) loads as what is
        // at its path, and the binding's compile checks that kind against the verb.
        const AssetRef dependency = assets.Current(declared);
        // What a texture is to a dedicated host: in the content, and nothing it can hold.
        if (assets.Resolve(dependency.Path, dependency.Type) != nullptr && !assets.HasStore(dependency.Type))
            continue;
        if (std::find(Committing.begin(), Committing.end(), dependency.Path) != Committing.end())
        {
            Log.Error("dependency cycle between '{}' and '{}'",
                      staged.Record.Path, dependency.Path);
            return dependency.Path;
        }
        AssetLease lease = assets.LoadLease(dependency.Path, dependency.Type);
        if (!lease && staged.GoWithout(declared, assets.WhatCouldMend(dependency.Path)))
            continue;
        if (!lease)
        {
            Log.Error("'{}' depends on '{}', which did not load",
                      staged.Record.Path, dependency.Path);
            return dependency.Path;
        }
        out.push_back(std::move(lease));
    }
    return {};
}

AssetCommitResult<DataAssetHandle> DataAssetLoader::CommitTyped(AssetStaging&& staged, AssetSystem& assets)
{
    std::vector<AssetLease> dependencies;
    if (staged.IsValid())
        if (std::string failed = LoadDependencies(staged, assets, dependencies); !failed.empty())
            return AssetCommitResult<DataAssetHandle>::DependencyFailed(std::move(failed));
    return Commit(std::move(staged), std::move(dependencies));
}

AssetReloadOutcome DataAssetLoader::CommitReload(AssetStaging&& staged, AssetSystem& assets)
{
    std::vector<AssetLease> dependencies;
    if (staged.IsValid())
        if (std::string failed = LoadDependencies(staged, assets, dependencies); !failed.empty())
            return AssetReloadOutcome::Failed(std::format("depends on '{}', which did not load", failed));
    return Reload(std::move(staged), std::move(dependencies));
}

DataAssetHandle DataAssetLoader::CommitTyped(AssetStaging&& staged)
{
    if (!staged.Dependencies.empty())
    {
        Log.Error("'{}' declares dependencies and must commit through the "
                  "asset system",
                  staged.Record.Path);
        return {};
    }
    return Commit(std::move(staged), {});
}

bool DataAssetLoader::CommitReload(AssetStaging&& staged)
{
    if (!staged.Dependencies.empty())
    {
        Log.Error("'{}' declares dependencies and must reload through the "
                  "asset system",
                  staged.Record.Path);
        return false;
    }
    return Reload(std::move(staged), {});
}

DataAssetHandle DataAssetLoader::Commit(AssetStaging&& staged, std::vector<AssetLease> dependencies)
{
    if (!staged.IsValid())
    {
        Log.Error("commit of failed staging for '{}': {}",
                  staged.Record.Path, staged.Error);
        return {};
    }
    if (Cache == nullptr)
    {
        Log.Error("missing DataAssetCache for '{}'", staged.Record.Path);
        return {};
    }

    CompiledDataAsset* compiled = std::any_cast<CompiledDataAsset>(&staged.Payload);
    if (compiled == nullptr || compiled->Value == nullptr)
    {
        Log.Error("invalid compiled payload for '{}'", staged.Record.Path);
        return {};
    }

    DataAssetHandle handle = Cache->Register(staged.Record.Path,
                                             std::move(compiled->TypeName),
                                             std::move(compiled->Value),
                                             std::move(dependencies),
                                             std::move(staged.Sources));
    if (!handle.IsValid())
        Log.Error("failed to register '{}'", staged.Record.Path);
    return handle;
}

bool DataAssetLoader::Reload(AssetStaging&& staged, std::vector<AssetLease> dependencies)
{
    if (!staged.IsValid() || Cache == nullptr)
        return false;

    CompiledDataAsset* compiled = std::any_cast<CompiledDataAsset>(&staged.Payload);
    if (compiled == nullptr || compiled->Value == nullptr)
        return false;

    return Cache->ReloadInPlace(staged.Record.Path,
                                compiled->TypeName,
                                std::move(compiled->Value),
                                std::move(dependencies),
                                std::move(staged.Sources));
}
