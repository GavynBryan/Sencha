#include <render/static_mesh/StaticMeshCache.h>

#include <assets/static_mesh/MeshValidation.h>

StaticMeshCache::StaticMeshCache(LoggingProvider& logging, GpuBuffers buffers)
    : Log(logging.GetLogger<StaticMeshCache>())
    , Buffers(buffers)
{
    ReserveNullSlot();
}

StaticMeshCache::~StaticMeshCache()
{
    FreeAllEntries();
}

StaticMeshHandle StaticMeshCache::Create(const MeshGeometry& data)
{
    GpuStaticMesh mesh;
    if (!UploadMeshGeometryToGpu(Buffers, data, mesh, Log))
        return {};
    return Adopt({}, std::move(mesh));
}

StaticMeshHandle StaticMeshCache::CreateFromData(std::string_view name, const MeshGeometry& data,
                                                 MeshTriangles triangles)
{
    if (name.empty())
        return Create(data);

    if (StaticMeshHandle existing = FindRegisteredHandle(name, /*addRef*/ true); existing.IsValid())
        return existing;

    GpuStaticMesh mesh;
    if (!UploadMeshGeometryToGpu(Buffers, data, mesh, Log))
        return {};
    return Adopt(name, std::move(mesh), std::move(triangles));
}

StaticMeshHandle StaticMeshCache::Adopt(std::string_view name, GpuStaticMesh mesh, MeshTriangles triangles)
{
    if (!name.empty())
        if (StaticMeshHandle existing = FindRegisteredHandle(name, /*addRef*/ true); existing.IsValid())
        {
            DestroyGpuMesh(Buffers, mesh);
            return existing;
        }

    StaticMeshEntry entry;
    entry.Mesh = std::move(mesh);
    entry.Alive = true;
    KeepTriangles(entry, std::move(triangles), name);
    return AllocNamedHandle(name, std::move(entry));
}

StaticMeshHandle StaticMeshCache::Acquire(std::string_view name)
{
    return FindRegisteredHandle(name, true);
}

StaticMeshCacheHandle StaticMeshCache::AcquireOwned(std::string_view name)
{
    StaticMeshHandle handle = Acquire(name);
    if (!handle.IsValid())
        return {};

    return StaticMeshCacheHandle(this, handle, StaticMeshCacheHandle::NoAttach);
}

StaticMeshHandle StaticMeshCache::Find(std::string_view name) const
{
    return FindRegisteredHandle(name);
}

void StaticMeshCache::Destroy(StaticMeshHandle handle)
{
    Release(handle);
}

bool StaticMeshCache::ReloadInPlace(std::string_view path, const MeshGeometry& data, MeshTriangles triangles)
{
    GpuStaticMesh mesh;
    return UploadMeshGeometryToGpu(Buffers, data, mesh, Log)
        && ReloadInPlace(path, std::move(mesh), std::move(triangles));
}

bool StaticMeshCache::ReloadInPlace(std::string_view path, GpuStaticMesh mesh, MeshTriangles triangles)
{
    StaticMeshEntry* entry = Resolve(FindRegisteredHandle(path));
    if (entry == nullptr)
    {
        DestroyGpuMesh(Buffers, mesh);
        return false;
    }

    // Retire the old buffers through the deletion queue, then adopt the new
    // geometry. Generation, refcount, and the handle are untouched.
    DestroyGpuMesh(Buffers, entry->Mesh);
    entry->Mesh = std::move(mesh);
    DropTriangles(*entry);
    KeepTriangles(*entry, std::move(triangles), path);
    ++entry->ReloadCount;
    return true;
}

void StaticMeshCache::KeepTriangles(StaticMeshEntry& entry, MeshTriangles triangles, std::string_view path)
{
    if (triangles.Empty())
        return;
    const std::size_t bytes = triangles.Bytes();
    if (KeptTriangleBytes + bytes <= MaxKeptTriangleBytes)
    {
        KeptTriangleBytes += bytes;
        entry.Triangles = std::move(triangles);
        return;
    }
    entry.TrianglesRefused = true;
    if (++MeshesRefusedTriangles == 1)
        Log.Warn("static mesh '{}' keeps no triangles for decals: its {} KiB do not fit with the {} KiB other meshes "
                 "keep, and decals.max_receiver_bytes is {} KiB. Not repeated for the next meshes",
                 path, bytes / 1024, KeptTriangleBytes / 1024, MaxKeptTriangleBytes / 1024);
}

void StaticMeshCache::DropTriangles(StaticMeshEntry& entry)
{
    KeptTriangleBytes -= entry.Triangles.Bytes();
    entry.Triangles = {};
    if (!entry.TrianglesRefused)
        return;
    entry.TrianglesRefused = false;
    if (--MeshesRefusedTriangles == 0)
        Log.Info("no static mesh is left that was refused room for its triangles");
}

const GpuStaticMesh* StaticMeshCache::Get(StaticMeshHandle handle) const
{
    const StaticMeshEntry* entry = Resolve(handle);
    return entry ? &entry->Mesh : nullptr;
}

const MeshTriangles* StaticMeshCache::Triangles(StaticMeshHandle handle) const
{
    const StaticMeshEntry* entry = Resolve(handle);
    return entry != nullptr && !entry->Triangles.Empty() ? &entry->Triangles : nullptr;
}

uint32_t StaticMeshCache::ReloadCount(StaticMeshHandle handle) const
{
    const StaticMeshEntry* entry = Resolve(handle);
    return entry != nullptr ? entry->ReloadCount : 0;
}

std::string_view StaticMeshCache::GetName(StaticMeshHandle handle) const
{
    return GetRegisteredPath(handle);
}

bool StaticMeshCache::IsAlive(StaticMeshHandle handle) const
{
    const StaticMeshEntry* entry = Resolve(handle);
    return entry != nullptr && entry->Alive;
}

void StaticMeshCache::OnFree(StaticMeshEntry& entry)
{
    DestroyGpuMesh(Buffers, entry.Mesh);
    DropTriangles(entry);
    entry.Alive = false;
}

bool StaticMeshCache::IsEntryLive(const StaticMeshEntry& entry) const
{
    return entry.Alive;
}
