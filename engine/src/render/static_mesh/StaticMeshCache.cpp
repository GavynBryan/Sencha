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

StaticMeshHandle StaticMeshCache::CreateFromData(std::string_view name, const MeshGeometry& data)
{
    if (name.empty())
        return Create(data);

    if (StaticMeshHandle existing = FindRegisteredHandle(name, /*addRef*/ true); existing.IsValid())
        return existing;

    GpuStaticMesh mesh;
    if (!UploadMeshGeometryToGpu(Buffers, data, mesh, Log))
        return {};
    return Adopt(name, std::move(mesh));
}

StaticMeshHandle StaticMeshCache::Adopt(std::string_view name, GpuStaticMesh mesh)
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

bool StaticMeshCache::ReloadInPlace(std::string_view path, const MeshGeometry& data)
{
    GpuStaticMesh newMesh;
    if (!UploadMeshGeometryToGpu(Buffers, data, newMesh, Log))
        return false;

    StaticMeshEntry* entry = Resolve(FindRegisteredHandle(path));
    if (entry == nullptr)
    {
        // Not resident — nothing to swap. Discard the buffers we just built.
        DestroyGpuMesh(Buffers, newMesh);
        return false;
    }

    // Retire the old buffers through the deletion queue, then adopt the new
    // geometry. Generation, refcount, and the handle are untouched.
    DestroyGpuMesh(Buffers, entry->Mesh);
    entry->Mesh = std::move(newMesh);
    return true;
}

const GpuStaticMesh* StaticMeshCache::Get(StaticMeshHandle handle) const
{
    const StaticMeshEntry* entry = Resolve(handle);
    return entry ? &entry->Mesh : nullptr;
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
    entry.Alive = false;
}

bool StaticMeshCache::IsEntryLive(const StaticMeshEntry& entry) const
{
    return entry.Alive;
}
