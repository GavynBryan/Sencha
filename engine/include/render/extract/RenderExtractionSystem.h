#pragma once

#include <anim/AnimPosePool.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <render/extract/Camera.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/RenderQueue.h>
#include <anim/SkeletonCache.h>
#include <render/SkinnedPoseFrameData.h>
#include <render/outline/OutlineFrame.h>
#include <render/StaticMeshComponent.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/TextureHandle.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <zone/DisplacedEntities.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

class Logger;
class StraddlingMeshTable;
class TextureCache;
struct MeshOverrides;
struct PresentedWith;

// One resident zone's baked-lighting atlas and the AO plane sharing its layout,
// keyed by the storage partition whose meshes it applies to. A zone that baked
// no lighting contributes no binding.
struct ZoneLightmapBinding
{
    StoragePartitionId Partition;
    TextureHandle Texture;
    TextureHandle Ao;
};

// Bindless indices for one partition, in the form draw items carry them.
struct ZoneLightmapIndices
{
    std::uint32_t Lightmap = UINT32_MAX;
    std::uint32_t Ao = UINT32_MAX;
};

// Gathers the lightmap binding of every partition in `partitions` that authored
// one. Several zones can be resident at once and each owns its own atlas, so
// the result is per partition, never per world. Pure: resolves no GPU handle
// and touches no cache, so it is testable without a device.
void CollectZoneLightmaps(
    const World& world,
    const StoragePartitionSet& partitions,
    std::vector<ZoneLightmapBinding>& out);

// Turns each binding's texture handles into the bindless slots draw items
// carry. A handle the cache cannot resolve leaves that slot invalid, which the
// shader reads as "no baked contribution" rather than as an error.
void ResolveZoneLightmapIndices(
    std::span<const ZoneLightmapBinding> bindings,
    const TextureCache& textures,
    std::vector<std::pair<StoragePartitionId, ZoneLightmapIndices>>& out);

// Scatters already-resolved per-partition indices into a table indexed by
// partition value, so the extraction loop answers "which atlas does this chunk
// sample?" with one bounds check and one index. Entries for partitions without
// a lightmap keep the invalid default. Pure.
void BuildZoneLightmapTable(
    std::span<const std::pair<StoragePartitionId, ZoneLightmapIndices>> resolved,
    std::vector<ZoneLightmapIndices>& table);

// Reads a partition's entry out of a table built above. Partitions past the
// table's end have no lightmap.
[[nodiscard]] ZoneLightmapIndices LookupZoneLightmap(
    std::span<const ZoneLightmapIndices> table,
    StoragePartitionId partition);

enum class SkinnedPoseMatch : std::uint8_t
{
    // No pose yet, or no rig: the mesh draws at bind.
    Unposed,
    Posed,
    // The rig poses a skeleton the mesh does not skin; the mesh draws at bind.
    OtherSkeleton,
};

[[nodiscard]] SkinnedPoseMatch MatchSkinnedPose(const AnimPosePool::Slot* pose, SkeletonHandle meshSkeleton,
                                                std::size_t meshJoints);

// The read-only caches one extraction resolves against. `Textures` stays
// optional: without it, items carry no lightmap. Holds references into the
// caller's frame and owns nothing, so constructing one allocates nothing.
struct RenderExtractCaches
{
    const StaticMeshCache& Meshes;
    const MaterialCache& Materials;
    const MaterialSetCache& MaterialSets;
    const TextureCache* Textures = nullptr;
    // Optional: without it, skinned components extract nothing and a scene of
    // static meshes pays nothing.
    const SkinnedMeshCache* SkinnedMeshes = nullptr;
    // Optional: what a rig's pose is palettized against. Without it, skinned
    // instances stay at bind (identity palette), which is the rest-pose draw.
    const SkeletonCache* Skeletons = nullptr;
};

// Emits one RenderQueueItem per enabled mesh section of every entity standing in
// the partitions' zones (CollectDisplacedInto). docs/renderer/frame.md, "Extract".
class RenderExtractionSystem
{
public:
    // `log` hears, once per entity, of a rig posing another skeleton than its mesh skins.
    explicit RenderExtractionSystem(Logger* log = nullptr)
        : Log(log)
    {
    }

    // `interpolationAlpha` is how far this frame sits past the last completed
    // simulation tick (PresentationTime::Alpha). Entities carrying
    // WorldTransformHistory render the blend at that point; everything else
    // renders its live WorldTransform.
    // `skinnedPoses`, when given, receives one instance (and its joint
    // palette) per visible skinned entity; emitted items carry the matching
    // PoseSlot. Null keeps skinned items on their rest geometry.
    // `straddling` meshes are drawn as the halves on the partitions' sides of their links.
    void Extract(
        const World& world,
        const StoragePartitionSet& partitions,
        const RenderExtractCaches& caches,
        const CameraRenderData& camera,
        RenderQueue& queue,
        double interpolationAlpha = 1.0,
        SkinnedPoseFrameData* skinnedPoses = nullptr,
        OutlineFrame* outlines = nullptr,
        const StraddlingMeshTable* straddling = nullptr);

    // Same extraction with the caches spelled out. Retained for callers built
    // against the older signature; forwards to the bundled form.
    void Extract(
        const World& world,
        const StoragePartitionSet& partitions,
        const StaticMeshCache& meshes,
        const MaterialCache& materials,
        const MaterialSetCache& materialSets,
        const CameraRenderData& camera,
        RenderQueue& queue,
        const TextureCache* textures = nullptr,
        double interpolationAlpha = 1.0);

    // Only what baked lighting also counts on: still meshes that neither follow a viewer nor cross a link.
    void ExtractStill(const World& world, const StoragePartitionSet& partitions, const RenderExtractCaches& caches,
                      const CameraRenderData& camera, RenderQueue& queue);

private:
    struct ViewTarget
    {
        const RenderExtractCaches& Caches;
        const CameraRenderData& Camera;
        RenderQueue& Queue;
        OutlineFrame* Outlines = nullptr;
    };

    // One entity's mesh, read from its chunk row or looked up alone.
    template <typename Renderer>
    struct MeshRow
    {
        EntityId Entity;
        const Renderer& Mesh;
        const MeshOverrides* Overrides = nullptr;
        EntityId PresentedWith;
        EntityImage Image = EntityImage::WhereItStands();

        [[nodiscard]] MeshRow CarriedAs(EntityImage image) const
        {
            MeshRow carried = *this;
            carried.Image = image;
            return carried;
        }
    };

    // What a chunk holds of its rows' meshes.
    template <typename Renderer>
    struct MeshColumns
    {
        std::span<const Renderer> Meshes;
        std::span<const MeshOverrides> Overrides;
        std::span<const PresentedWith> Roots;

        template <typename ChunkView>
        [[nodiscard]] static MeshColumns Of(ChunkView& view);
        [[nodiscard]] MeshRow<Renderer> Row(EntityId entity, std::uint32_t row) const;
    };

    // An entity's pose slot, registered by the first of its draws in a view that
    // survives the cull and shared by the rest.
    struct PoseRegistration
    {
        bool Registered = false;
        std::uint32_t Slot = UINT32_MAX;
    };

    // The jobs one extraction performs, in call order. Each fills or reads the
    // retained members below; none holds state of its own.
    void ResolveLightmaps(const World& world, const StoragePartitionSet& partitions,
                          const TextureCache* textures);
    void EnsureQueries(const World& world, bool skinnedRegistered);
    void EmitStaticMeshes(const StoragePartitionSet& partitions, const ViewTarget& target,
                          double interpolationAlpha);
    void EmitStillMeshes(const World& world, const StoragePartitionSet& partitions, const ViewTarget& target);
    void EmitSkinnedMeshes(const World& world, const StoragePartitionSet& partitions, const ViewTarget& target,
                           double interpolationAlpha, SkinnedPoseFrameData* skinnedPoses);
    void EmitDisplacedMeshes(const World& world, const ViewTarget& target, double interpolationAlpha,
                             SkinnedPoseFrameData* skinnedPoses);
    void EmitStraddlingMeshes(const World& world, const StoragePartitionSet& partitions,
                              const StraddlingMeshTable& straddling, const ViewTarget& target,
                              double interpolationAlpha, SkinnedPoseFrameData* skinnedPoses);

    // `poseAt` is called once, after everything that can drop the row has.
    template <typename Renderer, typename Cache, typename PoseAt, typename Configure, typename Outline>
    static void EmitMesh(const MeshRow<Renderer>& row, const Cache& cache, PoseAt&& poseAt, const ViewTarget& target,
                         const std::optional<Plane>& clipPlane, Configure&& configure, Outline&& outline);
    template <typename PoseAt>
    static void EmitStaticMesh(const MeshRow<StaticMeshComponent>& row, PoseAt&& poseAt, ZoneLightmapIndices lightmap,
                               const ViewTarget& target, const std::optional<Plane>& clipPlane = std::nullopt);
    template <typename PoseAt>
    void EmitSkinnedMesh(const World& world, const MeshRow<SkinnedMeshComponent>& row, PoseAt&& poseAt,
                         double poseAlpha, SkinnedPoseFrameData* skinnedPoses, const ViewTarget& target,
                         PoseRegistration& registration, const std::optional<Plane>& clipPlane = std::nullopt);
    // Poses the palette from the pose pass's rig pose (`poseAlpha` of the way
    // from last tick's to this one's), else bind identity. Returns UINT32_MAX
    // when the mesh carries no skinning data.
    [[nodiscard]] std::uint32_t RegisterSkinnedPose(
        const World& world, const RenderExtractCaches& caches,
        const SkinnedMeshComponent& renderer, EntityId entity, double poseAlpha,
        SkinnedPoseFrameData& skinnedPoses);

    Logger* Log = nullptr;
    std::unordered_set<EntityId, EntityIdHash> WarnedOtherSkeleton;
    const World* LastWorld = nullptr;
    std::optional<Query<Read<WorldTransform>,
                        Read<StaticMeshComponent>,
                        Without<WorldTransformHistory>>> CachedQuery;
    std::optional<Query<Read<WorldTransformHistory>,
                        Read<StaticMeshComponent>>> CachedInterpolatedQuery;
    // Scratch for one instance's palette, reused across instances and frames.
    std::vector<Mat4> PaletteScratch;
    std::optional<Query<Read<WorldTransform>,
                        Read<SkinnedMeshComponent>,
                        Without<WorldTransformHistory>>> CachedSkinnedQuery;
    std::optional<Query<Read<WorldTransformHistory>,
                        Read<SkinnedMeshComponent>>> CachedSkinnedInterpolatedQuery;
    // Retained across frames so a steady-state extract allocates nothing; both
    // are rebuilt from scratch each call.
    std::vector<ZoneLightmapBinding> LightmapBindings;
    std::vector<std::pair<StoragePartitionId, ZoneLightmapIndices>> ResolvedLightmaps;
    std::vector<ZoneLightmapIndices> LightmapTable;
    DisplacedInView Displaced;
};
