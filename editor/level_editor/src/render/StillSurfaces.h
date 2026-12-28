#pragma once

#include <render/MaterialCache.h>
#include <render/ReflectedContent.h>
#include <render/RenderQueue.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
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

    // One for each block of kBlockMetres a side that holds any. Every room's picture asks each part whether it is in
    // reach, and a level holds thousands of surfaces.
    [[nodiscard]] std::span<const ReflectedPart> Parts() const { return Blocks; }
    void AppendInView(const CameraRenderData& camera, RenderQueue& queue) const;

    static constexpr float kBlockMetres = 32.0f;

private:
    using BlockPlace = std::array<std::int32_t, 3>;

    void AddToBlocks(std::span<const RenderQueueItem> added);
    [[nodiscard]] ReflectedPart& BlockAt(const Vec3d& point);

    RenderQueue Surfaces;
    std::vector<ReflectedPart> Blocks;
    std::map<BlockPlace, std::size_t> BlockIndices;
};
