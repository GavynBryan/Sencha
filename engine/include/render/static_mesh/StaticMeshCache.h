#pragma once

#include <core/assets/AssetCache.h>
#include <core/handle/Owned.h>
#include <core/logging/LoggingProvider.h>
#include <render/static_mesh/GpuStaticMesh.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <render/static_mesh/StaticMeshHandle.h>

#include <cstdint>
#include <string>
#include <string_view>


struct StaticMeshEntry
{
    GpuStaticMesh Mesh;
    uint32_t Generation = 0;
    uint32_t RefCount = 0;
    std::string PathKey;
    bool Alive = false;
};

class StaticMeshCache;
using StaticMeshCacheHandle = Owned<StaticMeshHandle>;

class StaticMeshCache final
    : public AssetCache<StaticMeshCache, StaticMeshHandle, StaticMeshEntry, AssetType::StaticMesh>
{
public:
    StaticMeshCache(LoggingProvider& logging, GpuBuffers buffers);
    ~StaticMeshCache() override;

    StaticMeshCache(const StaticMeshCache&) = delete;
    StaticMeshCache& operator=(const StaticMeshCache&) = delete;
    StaticMeshCache(StaticMeshCache&&) = delete;
    StaticMeshCache& operator=(StaticMeshCache&&) = delete;

    [[nodiscard]] StaticMeshHandle Create(const MeshGeometry& data);
    [[nodiscard]] StaticMeshHandle CreateFromData(std::string_view name, const MeshGeometry& data);

    // Registers a mesh whose buffers already exist and takes them over; with a
    // `name` already resident, frees `mesh` and returns that handle.
    [[nodiscard]] StaticMeshHandle Adopt(std::string_view name, GpuStaticMesh mesh);

    [[nodiscard]] StaticMeshHandle Acquire(std::string_view name);
    [[nodiscard]] StaticMeshCacheHandle AcquireOwned(std::string_view name);
    [[nodiscard]] StaticMeshHandle Find(std::string_view name) const;
    void Destroy(StaticMeshHandle handle);

    // Hot reload (Stage 6b): swaps the geometry of an existing resident entry
    // in place, keeping slot/generation/refcount/handle, and retires the old
    // GPU buffers through the deletion queue. Returns false if `path` has no
    // live entry — nothing to swap, and the next normal load picks up the new
    // bytes.
    [[nodiscard]] bool ReloadInPlace(std::string_view path, const MeshGeometry& data);

    [[nodiscard]] const GpuStaticMesh* Get(StaticMeshHandle handle) const;
    [[nodiscard]] std::string_view GetName(StaticMeshHandle handle) const;
    [[nodiscard]] bool IsAlive(StaticMeshHandle handle) const;

private:
    friend class AssetCache<StaticMeshCache, StaticMeshHandle, StaticMeshEntry, AssetType::StaticMesh>;

    void OnFree(StaticMeshEntry& entry);
    bool IsEntryLive(const StaticMeshEntry& entry) const;

    Logger& Log;
    GpuBuffers Buffers;
};
