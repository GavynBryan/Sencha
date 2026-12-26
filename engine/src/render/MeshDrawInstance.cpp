#include <render/MeshDrawInstance.h>

#include <math/geometry/3d/Frustum.h>
#include <render/RenderQueue.h>
#include <render/SectionMaterial.h>
#include <render/decal_marks/DecalMarks.h>

namespace
{
// Everything about an item but which section it is and what that is drawn with.
RenderQueueItem ItemPlacedAs(const MeshDrawInstance& instance, const GpuStaticMesh& mesh)
{
    RenderQueueItem item{};
    item.Mesh = instance.Mesh;
    item.SkinnedMesh = instance.SkinnedMesh;
    item.WorldMatrix = instance.WorldMatrix;
    item.WorldBounds = instance.WorldBounds;
    item.CameraDepth = instance.CameraDepth;
    // Without lightmap UVs every lookup would land on the atlas's first texel, so it samples neither plane.
    if (mesh.HasLightmapUvs)
    {
        item.LightmapTextureIndex = instance.LightmapTextureIndex;
        item.AoTextureIndex = instance.AoTextureIndex;
    }
    item.LightmapScaleBias = instance.LightmapScaleBias;
    item.PoseSlot = instance.PoseSlot;
    item.ClipPlane = instance.ClipPlane;
    item.DecalOrder = instance.DecalOrder;
    return item;
}
} // namespace

std::uint32_t EmitMeshSections(const MeshDrawInstance& instance,
                               const GpuStaticMesh& mesh,
                               std::span<const MaterialHandle> slotMaterials,
                               const MaterialCache& materials,
                               RenderQueue& queue)
{
    if (slotMaterials.empty())
        return 0;

    RenderQueueItem item = ItemPlacedAs(instance, mesh);
    item.Tint = instance.Tint;
    item.Sweep = instance.Sweep;
    std::uint32_t emitted = 0;
    const auto sectionCount = static_cast<std::uint32_t>(mesh.Sections.size());
    for (std::uint32_t sectionIndex = 0; sectionIndex < sectionCount; ++sectionIndex)
    {
        if ((instance.SectionMask & (1u << sectionIndex)) == 0)
            continue;

        const MaterialHandle materialHandle =
            ResolveSectionMaterial(mesh, sectionIndex, slotMaterials);
        const Material* material = materials.Get(materialHandle);
        if (material == nullptr)
            continue;

        item.SectionIndex = sectionIndex;
        item.DrawWith(materialHandle, *material);
        queue.Add(item);
        ++emitted;
    }
    return emitted;
}

void EmitMarkPieces(const MeshDrawInstance& instance, const GpuStaticMesh& mesh, std::span<const DecalMarkDraw> pieces,
                    const MaterialCache& materials, const Frustum& view, RenderQueue& queue)
{
    if (pieces.empty())
        return;
    RenderQueueItem item = ItemPlacedAs(instance, mesh);
    for (const DecalMarkDraw& piece : pieces)
    {
        const Material* material = materials.Get(piece.Material);
        item.WorldBounds = TransformAabb(piece.Bounds, instance.WorldMatrix);
        if ((instance.SectionMask & (1u << piece.Section)) == 0 || material == nullptr
            || !view.IntersectsAabb(item.WorldBounds))
            continue;
        item.SectionIndex = piece.Section;
        item.DrawWith(piece.Material, *material);
        item.Mark = DrawnMarkPiece{
            .Slot = piece.Slot, .IndexCount = piece.IndexCount, .LandingOrder = piece.LandingOrder, .Opacity = piece.Opacity
        };
        queue.Add(item);
    }
}
