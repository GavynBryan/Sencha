#pragma once

#include <math/Mat.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Plane.h>
#include <render/Material.h>
#include <render/MeshTint.h>
#include <render/OpeningCut.h>
#include <render/skinned_mesh/SkinnedMeshHandle.h>
#include <render/static_mesh/StaticMeshHandle.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// The forward opaque pipeline family, three independent binary axes packed into
// the id: bit 0 double-sided, bit 1 unlit, bit 2 alpha-masked. The bits are the
// contract -- the pass builds each variant from them, and the debug families
// select their own narrower axes by masking, rather than by a parallel table
// that would have to be kept in step.
enum class OpaquePipelineId : uint8_t
{
    StandardLitBack = 0,
    StandardLitDoubleSided = 1,
    UnlitBack = 2,
    UnlitDoubleSided = 3,
    StandardLitBackMasked = 4,
    StandardLitDoubleSidedMasked = 5,
    UnlitBackMasked = 6,
    UnlitDoubleSidedMasked = 7,
};

inline constexpr std::size_t kOpaquePipelineCount = 8;

inline constexpr uint8_t kOpaquePipelineDoubleSidedBit = 1u;
inline constexpr uint8_t kOpaquePipelineUnlitBit = 2u;
inline constexpr uint8_t kOpaquePipelineMaskedBit = 4u;

[[nodiscard]] constexpr OpaquePipelineId SelectOpaquePipeline(const Material& material)
{
    uint8_t id = 0;
    if (material.DoubleSided)
        id |= kOpaquePipelineDoubleSidedBit;
    if (material.Shading == MaterialShading::Unlit)
        id |= kOpaquePipelineUnlitBit;
    // This picks the pipeline within a pass, not the pass: ResolveMaterialPass does that,
    // and only Mask changes the pipeline, because it cuts fragments.
    if (material.AlphaMode == MaterialAlphaMode::Mask)
        id |= kOpaquePipelineMaskedBit;
    return static_cast<OpaquePipelineId>(id);
}

// A piece of a mark, drawn from its slot of the marks' own buffers: docs/renderer/decals.md, "Marks".
struct DrawnMarkPiece
{
    std::uint32_t Slot = 0;
    std::uint32_t IndexCount = 0;
    std::uint32_t LandingOrder = 0; // which of two marks that overlap lies on top, the higher
    float Opacity = 1.0f;
};

//=============================================================================
// RenderQueueItem
//
// A single draw call's worth of data extracted from the scene. SortKey is
// computed by BuildOpaqueSortKey() and encodes pass, pipeline, material, and
// depth so sorting produces a state-efficient draw order.
//=============================================================================
struct RenderQueueItem
{
    StaticMeshHandle Mesh;
    // Valid instead of Mesh for a skinned item (rest geometry resolved through
    // SkinnedMeshCache). Part of the run-merge identity: the two handle spaces
    // alias slot indices, so without it a static and a skinned item could
    // merge into one run and draw the wrong geometry.
    SkinnedMeshHandle SkinnedMesh;
    MaterialHandle Material;
    uint32_t SectionIndex = 0;
    Mat4 WorldMatrix = Mat4::Identity();
    Aabb3d WorldBounds = Aabb3d::Empty();
    float CameraDepth = 0.0f;
    ShaderPassId Pass = ShaderPassId::ForwardOpaque;
    OpaquePipelineId Pipeline = OpaquePipelineId::StandardLitBack;
    bool MayBePolished = false; // follows from the material, as the two above do
    // Bindless slot of the zone's baked-lighting atlas, or UINT32_MAX when the
    // item has none. Uniform per draw, so it joins the run-merge equality test
    // (the same mesh resident in two zones must not share one run).
    uint32_t LightmapTextureIndex = UINT32_MAX;
    // The zone's baked ambient-occlusion plane (same layout and UVs as the
    // atlas); UINT32_MAX leaves the ambient term unmodulated. Uniform per
    // draw, run-merge identity like the atlas index.
    uint32_t AoTextureIndex = UINT32_MAX;
    // Per-instance remap from the mesh's lightmap UVs into its atlas rect;
    // identity for cooked cells (their UVs are absolute atlas coordinates).
    // Varies freely within a run: per-instance data, never merge criteria.
    Vec4 LightmapScaleBias = Vec4{ 1.0f, 1.0f, 0.0f, 0.0f };
    // Index into the frame's SkinnedPoseFrameData for a posed skinned item;
    // UINT32_MAX draws the rest geometry. Run-merge identity: two entities
    // sharing one skinned mesh pose independently and must not merge into
    // one instanced draw.
    uint32_t PoseSlot = UINT32_MAX;
    // The side of a world plane drawn, for one half of a mesh straddling a link.
    // Per instance, so a clipped item merges with any clipped item and never
    // with an unclipped one: the two draw with different pipelines.
    std::optional<Plane> ClipPlane = std::nullopt;
    // Decals only: which of two that overlap lies on top, the higher.
    std::int32_t DecalOrder = 0;
    // Set for a piece of a mark, which lies on the mesh and section named above. Never merges.
    std::optional<DrawnMarkPiece> Mark = std::nullopt;
    // The openings cut out of the mesh, one bit for each of the queue's OpeningCuts.
    // Uniform per draw, run-merge identity.
    uint32_t OpeningCutMask = 0;
    // Both uniform per draw, run-merge identity.
    PackedMeshTint Tint;
    Vec4 Sweep{}; // SweepInWorld
    uint64_t SortKey = 0;

    // A half behind a plane or a wall with an opening cut out: either takes the pipelines that discard.
    [[nodiscard]] bool IsDrawnInPart() const { return ClipPlane.has_value() || OpeningCutMask != 0; }

    // The material, and the pass and pipeline that follow from it.
    void DrawWith(MaterialHandle handle, const ::Material& material)
    {
        Material = handle;
        Pass = ResolveMaterialPass(material);
        Pipeline = SelectOpaquePipeline(material);
        MayBePolished = ::MayBePolished(material);
    }
};

[[nodiscard]] uint64_t BuildOpaqueSortKey(const RenderQueueItem& item);

// A run of consecutive entries of a draw order that share pipeline, mesh, section,
// and material: one instanced draw call. Built by Sort() from the actual
// item fields, so truncated sort-key bits cannot compromise correctness.
struct RenderQueueRun
{
    uint32_t First = 0;
    uint32_t Count = 0;
};

// What one draw of a queue covers, in the order a view draws them: every queue's opaque
// surfaces, then every queue's decals over them, then what blends over both.
enum class MeshLayer : std::uint8_t
{
    Opaque,
    Decal,
    Blended,
};

// A layer of a queue in draw order: `Order` indexes `Items`, and each run spans entries of `Order`.
struct SortedMeshLayer
{
    MeshLayer Layer;
    std::span<const RenderQueueItem> Items;
    std::span<const uint32_t> Order;
    std::span<const RenderQueueRun> Runs;
};

// Consecutive entries of one queue's decal order.
struct DecalStretch
{
    uint32_t Queue = 0; // its place among the queues of the view
    uint32_t First = 0;
    uint32_t Count = 0;

    friend bool operator==(const DecalStretch&, const DecalStretch&) = default;
};

// The decals of all the queues one view draws, in the order they draw: placed ones by DecalOrder, then marks by age,
// and of those alike an earlier queue's under a later one's. Each of `queues` is a queue's SortedDecals. `taken` is
// caller-retained scratch.
void OrderDecalsOfQueues(std::span<const SortedMeshLayer> queues, std::vector<DecalStretch>& stretches,
                         std::vector<uint32_t>& taken);

// The part of `run` that lies in the entries from `first` on, `count` of them. Without any, Count is zero.
[[nodiscard]] RenderQueueRun PartOfRunWithin(const RenderQueueRun& run, uint32_t first, uint32_t count);

// One view's draws for one frame, already culled: Reset, Add, Sort, then draw.
class RenderQueue
{
public:
    void Reset();
    // Puts the item in the list its Pass names.
    void Add(const RenderQueueItem& item);
    [[nodiscard]] std::vector<RenderQueueItem>& Opaque() { return OpaqueItems; }
    [[nodiscard]] const std::vector<RenderQueueItem>& Opaque() const { return OpaqueItems; }
    // Orders the opaque items and the decals. Needed again after the last cut.
    void Sort();

    [[nodiscard]] SortedMeshLayer SortedOpaque() const
    {
        return { MeshLayer::Opaque, OpaqueItems, OpaqueOrderIndices, OpaqueRunList };
    }

    // Placed decals draw by DecalOrder and marks over them by age, then by mesh and section, never by
    // material or distance. At one DecalOrder, which lies on top is arbitrary and can change between loads.
    [[nodiscard]] const std::vector<RenderQueueItem>& Decals() const { return DecalItems; }
    [[nodiscard]] SortedMeshLayer SortedDecals() const
    {
        return { MeshLayer::Decal, DecalItems, DecalOrderIndices, DecalRunList };
    }
    void ClearDecals();

    // Blended items are stored unsorted: their draw order is decided per view
    // by BuildTransparentOrder, because a host may replay one queue under
    // several cameras and back-to-front is a property of the camera.
    [[nodiscard]] const std::vector<RenderQueueItem>& Transparent() const
    {
        return TransparentItems;
    }

    // Cuts `opening` out of every item that comes within the cut's depth of its plane and inside
    // its rim, except a half its own plane already ends there. False, with nothing cut, when an
    // item touches it and the queue holds kMaxOpeningCuts already.
    [[nodiscard]] bool CutAtOpening(const ApertureFrame& opening);
    [[nodiscard]] std::span<const OpeningCut> OpeningCuts() const { return Cuts; }

    // How many opaque items since Reset may mirror what is on screen.
    [[nodiscard]] std::size_t MayBePolishedCount() const { return MayBePolishedItems; }

    // Whether an item since Reset is drawn in part, and so needs the pipelines that discard.
    [[nodiscard]] bool HasItemsDrawnInPart() const { return ItemsDrawnInPart; }

    // Whether a link is active this frame, so a half may be drawn through it: the pass
    // builds the pipelines that discard ahead of the first. Cleared by Reset.
    [[nodiscard]] bool LinksActive() const { return LinksActiveThisFrame; }
    void SetLinksActive(bool active) { LinksActiveThisFrame = active; }

private:
    void SortOpaque();
    void SortDecals();

    std::vector<RenderQueueItem> OpaqueItems;
    std::vector<RenderQueueItem> DecalItems;
    std::vector<RenderQueueItem> TransparentItems;
    std::vector<uint32_t> OpaqueOrderIndices;
    std::vector<RenderQueueRun> OpaqueRunList;
    std::vector<uint32_t> DecalOrderIndices;
    std::vector<RenderQueueRun> DecalRunList;
    // Reused (key, index) scratch for SortOpaque, kept across frames so the
    // per-frame sort does not reallocate.
    std::vector<std::pair<uint64_t, uint32_t>> OpaqueSortScratch;
    std::vector<OpeningCut> Cuts;
    // The items CutAtOpening found touching its opening, kept across calls so a cut allocates nothing.
    std::vector<uint32_t> TouchedOpaque;
    std::vector<uint32_t> TouchedDecals;
    std::vector<uint32_t> TouchedTransparent;
    std::size_t MayBePolishedItems = 0;
    bool ItemsDrawnInPart = false;
    bool LinksActiveThisFrame = false;
};

// Fills `order` with indices into `items`, farthest bounds centre from
// `viewPosition` first: BuildBackToFrontOrder (render/BackToFrontOrder.h) over
// the items' world bounds. `order` and `keys` are caller-retained scratch.
void BuildTransparentOrder(std::span<const RenderQueueItem> items,
                           const Vec3d& viewPosition,
                           std::vector<uint32_t>& order,
                           std::vector<uint64_t>& keys);
