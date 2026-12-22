#include <assets/scene/SceneAssetLoader.h>

#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <any>
#include <cstddef>
#include <format>
#include <string>
#include <utility>
#include <vector>

SceneAssetLoader::SceneAssetLoader(LoggingProvider& logging,
                                   SceneCache* cache,
                                   const ComponentSerializerRegistry* serializers)
    : Log(logging.GetLogger<SceneAssetLoader>())
    , Cache(cache)
    , Serializers(serializers)
{
}

AssetStaging SceneAssetLoader::LoadStaged(const AssetRecord& record, const AssetCatalog&)
{
    AssetStaging staging;
    staging.Record = record;

    if (Serializers == nullptr)
    {
        staging.Error = std::format(
            "no component serializer registry is wired, so scene '{}' cannot "
            "be schema-checked", record.Path);
        return staging;
    }

    std::vector<std::byte> bytes;
    if (!ReadAssetBytes(record, bytes))
    {
        staging.Error = std::format("could not read scene source for '{}'", record.Path);
        return staging;
    }

    SmapContents contents;
    SmapError error;
    if (!ReadSmap(bytes, *Serializers, contents, &error))
    {
        staging.Error = std::format("failed to parse .smap for '{}': {}",
                                    record.Path, error.Message);
        return staging;
    }

    staging.Payload = std::move(contents);
    return staging;
}

SceneHandle SceneAssetLoader::CommitTyped(AssetStaging&& staged)
{
    if (!staged.IsValid())
    {
        Log.Error("commit of failed staging for '{}': {}",
                  staged.Record.Path, staged.Error);
        return {};
    }

    if (Cache == nullptr)
    {
        Log.Error("missing SceneCache for '{}'", staged.Record.Path);
        return {};
    }

    SmapContents* contents = std::any_cast<SmapContents>(&staged.Payload);
    if (contents == nullptr)
    {
        Log.Error("staging payload for '{}' is not SmapContents",
                  staged.Record.Path);
        return {};
    }

    WarnOfSchemaChanges(staged.Record.Path, *contents);
    SceneHandle handle = Cache->Register(staged.Record.Path, std::move(*contents));
    if (!handle.IsValid())
        Log.Error("failed to register scene '{}'", staged.Record.Path);

    return handle;
}

bool SceneAssetLoader::CommitReload(AssetStaging&& staged)
{
    SmapContents* contents = std::any_cast<SmapContents>(&staged.Payload);
    if (!staged.IsValid() || Cache == nullptr || contents == nullptr)
        return false;
    WarnOfSchemaChanges(staged.Record.Path, *contents);
    return Cache->Replace(staged.Record.Path, std::move(*contents));
}

void SceneAssetLoader::WarnOfSchemaChanges(const std::string& path, const SmapContents& contents)
{
    for (const std::string& warning : contents.SchemaWarnings)
        Log.Warn("scene '{}' was {}", path, warning);
}
