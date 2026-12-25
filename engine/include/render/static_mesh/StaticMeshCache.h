#pragma once

#include <core/assets/AssetCache.h>
#include <core/handle/Owned.h>
#include <core/logging/LoggingProvider.h>
#include <render/static_mesh/GpuStaticMesh.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <assets/static_mesh/MeshTriangles.h>
#include <render/static_mesh/StaticMeshHandle.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>


// Room for the triangles of every mesh a level is likely to hold, measured in docs/renderer/constraints.md.
inline constexpr std::size_t kDefaultMaxKeptTriangleBytes = std::size_t{ 32 } << 20;

struct StaticMeshEntry
{
    GpuStaticMesh Mesh;
    MeshTriangles Triangles;
    bool TrianglesRefused = false; // it brought triangles and there was no room for them
    uint32_t ReloadCount = 0;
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

    // HostVisible is for a mesh made again and again as it is drawn: its upload waits for nothing.
    [[nodiscard]] StaticMeshHandle Create(const MeshGeometry& data, BufferMemory memory = BufferMemory::GpuOnly);
    // Keeps `triangles` beside the mesh when there is room (SetMaxKeptTriangleBytes). It draws the same without.
    [[nodiscard]] StaticMeshHandle CreateFromData(std::string_view name, const MeshGeometry& data,
                                                  MeshTriangles triangles = {});

    // Registers a mesh whose buffers already exist and takes them over; with a
    // `name` already resident, frees `mesh` and returns that handle.
    [[nodiscard]] StaticMeshHandle Adopt(std::string_view name, GpuStaticMesh mesh, MeshTriangles triangles = {});

    [[nodiscard]] StaticMeshHandle Acquire(std::string_view name);
    [[nodiscard]] StaticMeshCacheHandle AcquireOwned(std::string_view name);
    [[nodiscard]] StaticMeshHandle Find(std::string_view name) const;
    void Destroy(StaticMeshHandle handle);

    // Hot reload (Stage 6b): swaps the geometry of an existing resident entry
    // in place, keeping slot/generation/refcount/handle, and retires the old
    // GPU buffers through the deletion queue. Returns false if `path` has no
    // live entry — nothing to swap, and the next normal load picks up the new
    // bytes.
    [[nodiscard]] bool ReloadInPlace(std::string_view path, const MeshGeometry& data, MeshTriangles triangles);
    // The same with buffers that already exist, which it takes over or, returning false, frees.
    [[nodiscard]] bool ReloadInPlace(std::string_view path, GpuStaticMesh mesh, MeshTriangles triangles);

    // The most bytes of triangles every mesh together may keep. Meshes are served in the order they load: one
    // that does not fit keeps none until it is loaded again. Lowering it takes nothing from a mesh that has them.
    void SetMaxKeptTriangleBytes(std::size_t bytes) { MaxKeptTriangleBytes = bytes; }

    [[nodiscard]] const GpuStaticMesh* Get(StaticMeshHandle handle) const;
    // Null when the mesh keeps none.
    [[nodiscard]] const MeshTriangles* Triangles(StaticMeshHandle handle) const;
    // Goes up each time the mesh is reloaded under the same handle, when anything cut from it is out of date.
    [[nodiscard]] uint32_t ReloadCount(StaticMeshHandle handle) const;
    [[nodiscard]] std::string_view GetName(StaticMeshHandle handle) const;
    [[nodiscard]] bool IsAlive(StaticMeshHandle handle) const;

private:
    friend class AssetCache<StaticMeshCache, StaticMeshHandle, StaticMeshEntry, AssetType::StaticMesh>;

    void OnFree(StaticMeshEntry& entry);
    bool IsEntryLive(const StaticMeshEntry& entry) const;

    // Gives the entry these in place of what it kept, or none when they do not fit. `path` is for the log: an
    // entry has no path of its own until it is registered.
    void ReplaceTriangles(StaticMeshEntry& entry, MeshTriangles triangles, std::string_view path);
    // These two log each end of a run of refusals.
    void CountRefusal(std::string_view path, std::size_t bytes);
    void CountRefusedMeshGone();

    Logger& Log;
    GpuBuffers Buffers;
    std::size_t MaxKeptTriangleBytes = kDefaultMaxKeptTriangleBytes;
    std::size_t KeptTriangleBytes = 0;
    std::size_t ResidentMeshesRefused = 0;
    std::size_t RefusalsSinceWarning = 0; // counts those gone as well
};
