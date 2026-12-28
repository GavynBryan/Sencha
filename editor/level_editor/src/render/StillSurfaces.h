#pragma once

#include <render/MaterialCache.h>
#include <render/ReflectedContent.h>
#include <render/RenderQueue.h>

#include <span>
#include <vector>

struct CameraRenderData;
struct GpuStaticMesh;
struct MeshDrawInstance;

// The surfaces of a scene that stand still, ready to be drawn into any face of a room's picture.
class StillSurfaces
{
public:
    void Clear();
    // Its opaque sections and its decals. What blends is in no picture.
    void Add(const MeshDrawInstance& instance, const GpuStaticMesh& mesh, std::span<const MaterialHandle> slotMaterials,
             const MaterialCache& materials);

    [[nodiscard]] std::span<const ReflectedPart> Parts() const { return Listed; }
    void AppendInView(const CameraRenderData& camera, RenderQueue& queue) const;

private:
    void List(std::span<const RenderQueueItem> added);

    RenderQueue Surfaces;
    std::vector<ReflectedPart> Listed;
};
