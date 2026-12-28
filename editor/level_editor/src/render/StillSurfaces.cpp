#include "StillSurfaces.h"

#include <core/hash/Fnv1a.h>
#include <render/MeshDrawInstance.h>
#include <render/extract/Camera.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace
{
// A material or a mesh that is loaded anew keeps its handle: AssetSystem::ReloadCount tells of those.
[[nodiscard]] std::uint64_t ContentOf(const RenderQueueItem& item)
{
    std::uint64_t content = kFnv1aOffsetBasis;
    HashFnv1aValue(content, item.Mesh.ToToken());
    HashFnv1aValue(content, item.SectionIndex);
    HashFnv1aValue(content, item.Material.ToToken());
    HashFnv1aValue(content, item.WorldMatrix);
    HashFnv1aValue(content, item.LightmapTextureIndex);
    HashFnv1aValue(content, item.AoTextureIndex);
    HashFnv1aValue(content, item.LightmapScaleBias);
    HashFnv1aValue(content, item.DecalOrder);
    return content;
}

void AppendItemsInView(std::span<const RenderQueueItem> items, const CameraRenderData& camera, RenderQueue& queue)
{
    for (const RenderQueueItem& item : items)
    {
        if (!camera.ViewFrustum.IntersectsAabb(item.WorldBounds))
            continue;
        const Vec3d centre = item.WorldBounds.Center();
        RenderQueueItem seen = item;
        seen.CameraDepth = -(camera.View * Vec4(centre.X, centre.Y, centre.Z, 1.0f)).Z;
        queue.Add(seen);
    }
}
} // namespace

void StillSurfaces::Clear()
{
    Surfaces.Reset();
    Listed.clear();
}

void StillSurfaces::Add(const MeshDrawInstance& instance, const GpuStaticMesh& mesh,
                        std::span<const MaterialHandle> slotMaterials, const MaterialCache& materials)
{
    const std::size_t opaque = Surfaces.Opaque().size();
    const std::size_t decals = Surfaces.Decals().size();
    EmitMeshSections(instance, mesh, slotMaterials, materials, Surfaces);
    List(std::span(std::as_const(Surfaces).Opaque()).subspan(opaque));
    List(std::span(Surfaces.Decals()).subspan(decals));
}

void StillSurfaces::List(std::span<const RenderQueueItem> added)
{
    for (const RenderQueueItem& item : added)
        Listed.push_back(ReflectedPart{ .Content = ContentOf(item), .Bounds = item.WorldBounds });
}

void StillSurfaces::AppendInView(const CameraRenderData& camera, RenderQueue& queue) const
{
    AppendItemsInView(Surfaces.Opaque(), camera, queue);
    AppendItemsInView(Surfaces.Decals(), camera, queue);
}
