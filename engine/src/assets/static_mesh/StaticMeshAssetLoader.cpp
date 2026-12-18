#include <assets/static_mesh/StaticMeshAssetLoader.h>

#include <assets/static_mesh/MeshLoader.h>
#include <core/logging/LoggingProvider.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <format>
#include <string>
#include <utility>

StaticMeshAssetLoader::StaticMeshAssetLoader(LoggingProvider& logging, StaticMeshCache* cache)
    : Log(logging.GetLogger<StaticMeshAssetLoader>())
    , Cache(cache)
{
}

AssetStaging StaticMeshAssetLoader::LoadStaged(const AssetRecord& record, IAssetSource& source,
                                               const AssetPathsById&)
{
    AssetStaging staging;
    staging.Record = record;

    std::vector<std::byte> bytes;
    if (!ReadAssetBytes(source, record, bytes))
    {
        staging.Error = std::format("could not read static mesh source for '{}'", record.Path);
        return staging;
    }

    MeshGeometry data;
    std::string error;
    if (!LoadMeshFromBytes(bytes, data, &error))
    {
        staging.Error = std::format("failed to parse .smesh data for '{}': {}", record.Path, error);
        return staging;
    }

    staging.Payload = std::move(data);
    return staging;
}

StaticMeshHandle StaticMeshAssetLoader::CommitTyped(AssetStaging&& staged)
{
    if (!staged.IsValid())
    {
        Log.Error("commit of failed staging for '{}': {}",
                  staged.Record.Path, staged.Error);
        return {};
    }

    MeshGeometry* data = std::any_cast<MeshGeometry>(&staged.Payload);
    if (data == nullptr)
    {
        Log.Error("staging payload for '{}' is not MeshGeometry",
                  staged.Record.Path);
        return {};
    }

    if (!Cache)
    {
        Log.Error("missing StaticMeshCache for '{}'", staged.Record.Path);
        return {};
    }

    StaticMeshHandle handle = Cache->CreateFromData(staged.Record.Path, *data);
    if (!handle.IsValid())
        Log.Error("failed to upload static mesh '{}'", staged.Record.Path);

    return handle;
}

bool StaticMeshAssetLoader::CommitReload(AssetStaging&& staged)
{
    if (!staged.IsValid())
    {
        Log.Error("reload of failed staging for '{}': {}",
                  staged.Record.Path, staged.Error);
        return false;
    }

    MeshGeometry* data = std::any_cast<MeshGeometry>(&staged.Payload);
    if (data == nullptr)
    {
        Log.Error("reload payload for '{}' is not MeshGeometry",
                  staged.Record.Path);
        return false;
    }

    if (!Cache)
    {
        Log.Error("missing StaticMeshCache for reload of '{}'",
                  staged.Record.Path);
        return false;
    }

    return Cache->ReloadInPlace(staged.Record.Path, *data);
}
