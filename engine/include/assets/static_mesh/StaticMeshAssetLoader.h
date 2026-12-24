#pragma once

#include <assets/static_mesh/MeshGeometry.h>
#include <assets/static_mesh/MeshTriangles.h>
#include <assets/static_mesh/StaticMeshFormat.h>
#include <core/assets/AssetFormat.h>
#include <core/assets/AssetStager.h>
#include <core/logging/Logger.h>
#include <render/static_mesh/StaticMeshHandle.h>

class LoggingProvider;
class StaticMeshCache;

// What LoadStaged hands to a commit.
struct StagedStaticMesh
{
    MeshGeometry Geometry;
    MeshTriangles Triangles; // empty without a cache to keep them
};

//=============================================================================
// StaticMeshAssetLoader
//
// Staged-load contract for .smesh (docs/assets/pipeline.md, Decision C).
// Stage: bytes -> StagedStaticMesh (the static path rejects a skinned file).
// Commit: GPU upload via StaticMeshCache.
// Skinned meshes are a distinct asset type (SkinnedMeshAssetLoader).
//=============================================================================
class StaticMeshAssetLoader final : public IAssetStager
{
public:
    static constexpr AssetFormatRange kReads = AssetFormatRange::Only(kSmeshFormatVersion);

    StaticMeshAssetLoader(LoggingProvider& logging, StaticMeshCache* cache);

    [[nodiscard]] AssetStaging LoadStaged(const AssetRecord& record,
                                          const AssetCatalog& catalog) override;

    // Owner-thread commit returning the typed handle (refcount 1, owned by
    // the caller). The virtual Commit wraps this for heterogeneous drivers.
    [[nodiscard]] StaticMeshHandle CommitTyped(AssetStaging&& staged);

    // Owner-thread hot-reload commit (Stage 6b): swaps the staged geometry into
    // the existing resident entry in place (same handle, no new slot), retiring
    // the old GPU buffers. Returns false if the mesh is not resident — there is
    // nothing to reload, and the refreshed registry hash means the next normal
    // load picks up the new bytes.
    [[nodiscard]] bool CommitReload(AssetStaging&& staged);

private:
    // The staged mesh, or null after logging why it cannot be committed.
    [[nodiscard]] StagedStaticMesh* CommittableIn(AssetStaging& staged) const;

    Logger& Log;
    StaticMeshCache* Cache = nullptr;
};
