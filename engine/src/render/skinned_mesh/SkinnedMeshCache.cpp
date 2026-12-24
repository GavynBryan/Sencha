#include <render/skinned_mesh/SkinnedMeshCache.h>


#include <span>
#include <utility>

SkinnedMeshCache::SkinnedMeshCache(LoggingProvider& logging, GpuBuffers buffers)
    : Log(logging.GetLogger<SkinnedMeshCache>())
    , Buffers(buffers)
{
    ReserveNullSlot();
}

SkinnedMeshCache::~SkinnedMeshCache()
{
    FreeAllEntries();
}

SkinnedMeshHandle SkinnedMeshCache::CreateFromData(std::string_view name,
                                                   const SkinnedMeshData& data,
                                                   const SkeletonData& skeleton,
                                                   SkeletonCacheHandle ownedSkeleton)
{
    // Existing entry already owns its own skeleton reference; ownedSkeleton
    // releases on return.
    if (!name.empty())
        if (SkinnedMeshHandle existing = FindRegisteredHandle(name, /*addRef*/ true); existing.IsValid())
            return existing;

    GpuStaticMesh mesh;
    // Rest geometry is the pre-skin dispatch's input as well as a fallback
    // vertex stream, so it is created readable both ways.
    if (!UploadMeshGeometryToGpu(Buffers, data.Geometry, mesh, Log, MeshVertexAccess::VertexAndCompute))
        return {};

    BufferHandle influences;
    if (!data.Skinning.Influences.empty())
    {
        influences = UploadVertexSideStreamToGpu(
            Buffers, std::as_bytes(std::span(data.Skinning.Influences)),
            "Skinned mesh influences", Log);
        if (!influences.IsValid())
        {
            Log.Error("influence upload failed for '{}'", name);
            DestroyGpuMesh(Buffers, mesh);
            return {};
        }
    }
    return Adopt(name, std::move(mesh), influences, data.Skinning, std::move(ownedSkeleton),
                 BuildSkinnedJointBoxes(data.Geometry.Vertices, data.Skinning.Influences, skeleton));
}

SkinnedMeshHandle SkinnedMeshCache::Adopt(std::string_view name, GpuStaticMesh mesh, BufferHandle influences,
                                          MeshSkinning skinning, SkeletonCacheHandle ownedSkeleton,
                                          std::vector<SkinnedJointBox> jointBoxes)
{
    if (!name.empty())
        if (SkinnedMeshHandle existing = FindRegisteredHandle(name, /*addRef*/ true); existing.IsValid())
        {
            DestroyGpuMesh(Buffers, mesh);
            Buffers.Destroy(influences);
            return existing;
        }

    SkinnedMeshEntry entry;
    entry.Mesh = std::move(mesh);
    entry.Influences = influences;
    entry.Skinning = std::move(skinning);
    entry.JointBoxes = std::move(jointBoxes);
    entry.OwnedSkeleton = std::move(ownedSkeleton);
    entry.Alive = true;
    return AllocNamedHandle(name, std::move(entry));
}

SkinnedMeshHandle SkinnedMeshCache::Acquire(std::string_view name)
{
    return FindRegisteredHandle(name, true);
}

SkinnedMeshCacheHandle SkinnedMeshCache::AcquireOwned(std::string_view name)
{
    SkinnedMeshHandle handle = Acquire(name);
    if (!handle.IsValid())
        return {};
    return SkinnedMeshCacheHandle(this, handle, SkinnedMeshCacheHandle::NoAttach);
}

SkinnedMeshHandle SkinnedMeshCache::Find(std::string_view name) const
{
    return FindRegisteredHandle(name);
}

void SkinnedMeshCache::Destroy(SkinnedMeshHandle handle)
{
    Release(handle);
}

const GpuStaticMesh* SkinnedMeshCache::Get(SkinnedMeshHandle handle) const
{
    const SkinnedMeshEntry* entry = Resolve(handle);
    return entry ? &entry->Mesh : nullptr;
}

const MeshSkinning* SkinnedMeshCache::GetSkinning(SkinnedMeshHandle handle) const
{
    const SkinnedMeshEntry* entry = Resolve(handle);
    return entry ? &entry->Skinning : nullptr;
}

std::span<const SkinnedJointBox> SkinnedMeshCache::GetJointBoxes(SkinnedMeshHandle handle) const
{
    const SkinnedMeshEntry* entry = Resolve(handle);
    return entry != nullptr ? std::span<const SkinnedJointBox>(entry->JointBoxes) : std::span<const SkinnedJointBox>();
}

BufferHandle SkinnedMeshCache::GetInfluences(SkinnedMeshHandle handle) const
{
    const SkinnedMeshEntry* entry = Resolve(handle);
    return entry ? entry->Influences : BufferHandle{};
}

SkeletonHandle SkinnedMeshCache::GetSkeletonHandle(SkinnedMeshHandle handle) const
{
    const SkinnedMeshEntry* entry = Resolve(handle);
    return entry ? entry->OwnedSkeleton.GetToken() : SkeletonHandle{};
}

std::string_view SkinnedMeshCache::GetName(SkinnedMeshHandle handle) const
{
    return GetRegisteredPath(handle);
}

bool SkinnedMeshCache::IsAlive(SkinnedMeshHandle handle) const
{
    const SkinnedMeshEntry* entry = Resolve(handle);
    return entry != nullptr && entry->Alive;
}

void SkinnedMeshCache::OnFree(SkinnedMeshEntry& entry)
{
    DestroyGpuMesh(Buffers, entry.Mesh);
    Buffers.Destroy(entry.Influences);
    entry.Influences = {};
    entry.Skinning = {};
    entry.JointBoxes = {};
    entry.OwnedSkeleton.Reset(); // releases the skeleton reference
    entry.Alive = false;
}

bool SkinnedMeshCache::IsEntryLive(const SkinnedMeshEntry& entry) const
{
    return entry.Alive;
}
