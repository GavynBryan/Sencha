#include <assets/static_mesh/StaticMeshAssetLoader.h>

#include <assets/static_mesh/MeshLoader.h>
#include <core/logging/LoggingProvider.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <format>
#include <string>
#include <utility>

StaticMeshAssetLoader::StaticMeshAssetLoader(LoggingProvider& logging, StaticMeshCache* cache)
    : Log(logging.GetLogger<StaticMeshAssetLoader>())
    , Cache(cache)
{
}

AssetStaging StaticMeshAssetLoader::LoadStaged(const AssetRecord& record, const AssetCatalog&)
{
    AssetStaging staging;
    staging.Record = record;

    std::vector<std::byte> bytes;
    if (!ReadAssetBytes(record, bytes))
    {
        staging.Error = std::format("could not read static mesh source for '{}'", record.Path);
        return staging;
    }

    StagedStaticMesh mesh;
    std::string error;
    if (!LoadMeshFromBytes(bytes, mesh.Geometry, &error))
    {
        staging.Error = std::format("failed to parse .smesh data for '{}': {}", record.Path, error);
        return staging;
    }

    if (Cache != nullptr)
        mesh.Triangles = MeshTriangles(mesh.Geometry);
    staging.Payload = std::move(mesh);
    return staging;
}

StagedStaticMesh* StaticMeshAssetLoader::CommittableIn(AssetStaging& staged) const
{
    const std::string& path = staged.Record.Path;
    if (!staged.IsValid())
    {
        Log.Error("commit of failed staging for '{}': {}", path, staged.Error);
        return nullptr;
    }
    StagedStaticMesh* mesh = std::any_cast<StagedStaticMesh>(&staged.Payload);
    if (mesh == nullptr)
        Log.Error("staging payload for '{}' is not StagedStaticMesh", path);
    if (Cache == nullptr)
        Log.Error("missing StaticMeshCache for '{}'", path);
    return Cache != nullptr ? mesh : nullptr;
}

StaticMeshHandle StaticMeshAssetLoader::CommitTyped(AssetStaging&& staged)
{
    StagedStaticMesh* mesh = CommittableIn(staged);
    if (mesh == nullptr)
        return {};
    const StaticMeshHandle handle =
        Cache->CreateFromData(staged.Record.Path, mesh->Geometry, std::move(mesh->Triangles));
    if (!handle.IsValid())
        Log.Error("failed to upload static mesh '{}'", staged.Record.Path);
    return handle;
}

bool StaticMeshAssetLoader::CommitReload(AssetStaging&& staged)
{
    StagedStaticMesh* mesh = CommittableIn(staged);
    return mesh != nullptr
        && Cache->ReloadInPlace(staged.Record.Path, mesh->Geometry, std::move(mesh->Triangles));
}
