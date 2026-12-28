#include <render/RenderQueue.h>

#include <render/BackToFrontOrder.h>

#include <algorithm>
#include <cstring>
#include <numeric>
#include <optional>
#include <tuple>

uint64_t BuildOpaqueSortKey(const RenderQueueItem& item)
{
    // Key layout (MSB -> LSB):
    // [8b pass][3b pipeline][1b drawn in part][12b material][20b mesh][4b section][16b depth]
    //
    // The pipeline field is sized to hold every OpaquePipelineId, not merely
    // today's count: a value wider than its field carries into the pass bits
    // above it, which would sort a draw into another pass entirely. The
    // material field gives up the bit, and it is the field that can afford to
    // -- truncation there costs sort quality only, since runs are built from
    // the item fields rather than from the key.
    static_assert(kOpaquePipelineCount <= 8, "pipeline field is 3 bits wide");
    uint32_t depthBits = 0;
    std::memcpy(&depthBits, &item.CameraDepth, sizeof(depthBits));
    return (static_cast<uint64_t>(item.Pass) << 56)
         | (static_cast<uint64_t>(item.Pipeline) << 53)
         | (static_cast<uint64_t>(item.IsDrawnInPart() ? 1u : 0u) << 52)
         | (static_cast<uint64_t>(SlotIndex(item.Material) & 0xFFFu) << 40)
         | (static_cast<uint64_t>(SlotIndex(item.Mesh) & 0xFFFFFu) << 20)
         | (static_cast<uint64_t>(item.SectionIndex & 0xFu) << 16)
         | (depthBits >> 16);
}

void RenderQueue::Reset()
{
    OpaqueItems.clear();
    TransparentItems.clear();
    OpaqueOrderIndices.clear();
    OpaqueRunList.clear();
    ClearDecals();
    Cuts.clear();
    MayBePolishedItems = 0;
    ItemsDrawnInPart = false;
    LinksActiveThisFrame = false;
}

void RenderQueue::ClearDecals()
{
    DecalItems.clear();
    DecalOrderIndices.clear();
    DecalRunList.clear();
}

void RenderQueue::Add(const RenderQueueItem& item)
{
    ItemsDrawnInPart = ItemsDrawnInPart || item.IsDrawnInPart();
    switch (item.Pass)
    {
        case ShaderPassId::ForwardOpaque:
            OpaqueItems.push_back(item);
            OpaqueItems.back().SortKey = BuildOpaqueSortKey(OpaqueItems.back());
            MayBePolishedItems += item.MayBePolished ? 1u : 0u;
            break;
        // No sort key for either: the opaque key exists to group state, and grouping is
        // exactly what a draw over others must never do at the cost of order.
        case ShaderPassId::ForwardTransparent: TransparentItems.push_back(item); break;
        case ShaderPassId::ForwardDecal: DecalItems.push_back(item); break;
    }
}

void BuildTransparentOrder(std::span<const RenderQueueItem> items,
                           const Vec3d& viewPosition,
                           std::vector<uint32_t>& order,
                           std::vector<uint64_t>& keys)
{
    BuildBackToFrontOrder(static_cast<uint32_t>(items.size()), viewPosition,
                          [items](uint32_t index) { return items[index].WorldBounds.Center(); }, order, keys);
}

namespace
{
template <typename Touches>
void CollectIndicesOfTouchedItems(const std::vector<RenderQueueItem>& items, const Touches& touches,
                                  std::vector<uint32_t>& indices)
{
    indices.clear();
    for (uint32_t index = 0; index < items.size(); ++index)
        if (touches(items[index]))
            indices.push_back(index);
}
} // namespace

bool RenderQueue::CutAtOpening(const ApertureFrame& opening)
{
    const OpeningCut cut = MakeOpeningCut(opening);
    const float nearEnoughToPlane = cut.NormalAndHalfThickness.W;
    const float farEnoughInsideRim = PositionRoundingMetres(opening);
    const auto touches = [&](const RenderQueueItem& item) {
        return !item.ClipPlane.has_value()
            && BoxTouchesAperture(opening, item.WorldBounds, nearEnoughToPlane, -farEnoughInsideRim);
    };
    CollectIndicesOfTouchedItems(OpaqueItems, touches, TouchedOpaque);
    CollectIndicesOfTouchedItems(DecalItems, touches, TouchedDecals);
    CollectIndicesOfTouchedItems(TransparentItems, touches, TouchedTransparent);
    if (TouchedOpaque.empty() && TouchedDecals.empty() && TouchedTransparent.empty())
        return true;
    if (Cuts.size() >= kMaxOpeningCuts)
        return false;

    const uint32_t bit = 1u << Cuts.size();
    Cuts.push_back(cut);
    ItemsDrawnInPart = true;
    for (const uint32_t index : TouchedOpaque)
    {
        RenderQueueItem& item = OpaqueItems[index];
        item.OpeningCutMask |= bit;
        item.SortKey = BuildOpaqueSortKey(item);
    }
    for (const uint32_t index : TouchedDecals)
        DecalItems[index].OpeningCutMask |= bit;
    for (const uint32_t index : TouchedTransparent)
        TransparentItems[index].OpeningCutMask |= bit;
    return true;
}

namespace
{
// Whether two items differ only in what each instance carries.
bool DrawTogether(const RenderQueueItem& a, const RenderQueueItem& b)
{
    return !a.Mark.has_value()
        && !b.Mark.has_value()
        && a.Pipeline == b.Pipeline
        && a.Mesh == b.Mesh
        && a.SkinnedMesh == b.SkinnedMesh
        && a.PoseSlot == b.PoseSlot
        && a.SectionIndex == b.SectionIndex
        && a.Material == b.Material
        && a.Pass == b.Pass
        && a.ClipPlane.has_value() == b.ClipPlane.has_value()
        && a.OpeningCutMask == b.OpeningCutMask
        && a.Tint == b.Tint
        && a.Sweep == b.Sweep
        && a.LightmapTextureIndex == b.LightmapTextureIndex
        && a.AoTextureIndex == b.AoTextureIndex;
}

void MergeNeighboursIntoRuns(const std::vector<RenderQueueItem>& items, const std::vector<uint32_t>& order,
                             std::vector<RenderQueueRun>& runs)
{
    runs.clear();
    for (uint32_t i = 0; i < order.size(); ++i)
    {
        if (!runs.empty() && DrawTogether(items[order[i]], items[order[runs.back().First]]))
            ++runs.back().Count;
        else
            runs.push_back(RenderQueueRun{ .First = i, .Count = 1 });
    }
}
} // namespace

void RenderQueue::Sort()
{
    SortOpaque();
    SortDecals();
}

namespace
{
// Of two decals that overlap, the one with the higher lies on top: marks over placed ones.
std::pair<bool, std::int64_t> HeightAmongDecals(const RenderQueueItem& item)
{
    return item.Mark.has_value() ? std::pair(true, std::int64_t{ item.Mark->LandingOrder })
                                 : std::pair(false, std::int64_t{ item.DecalOrder });
}
} // namespace

void RenderQueue::SortDecals()
{
    DecalOrderIndices.resize(DecalItems.size());
    std::iota(DecalOrderIndices.begin(), DecalOrderIndices.end(), 0u);
    const auto placement = [this](uint32_t index) {
        const RenderQueueItem& item = DecalItems[index];
        return std::tuple(HeightAmongDecals(item), SlotIndex(item.Mesh), SlotIndex(item.SkinnedMesh), item.SectionIndex,
                          index);
    };
    std::ranges::sort(DecalOrderIndices, {}, placement);
    MergeNeighboursIntoRuns(DecalItems, DecalOrderIndices, DecalRunList);
}

namespace
{
// The queue whose next decal is lowest, the first of those alike; none when every decal is taken.
std::optional<uint32_t> QueueOfLowestDecal(std::span<const SortedMeshLayer> queues, std::span<const uint32_t> taken)
{
    std::optional<uint32_t> lowest;
    const auto nextHeight = [&](uint32_t queue) {
        return HeightAmongDecals(queues[queue].Items[queues[queue].Order[taken[queue]]]);
    };
    for (uint32_t queue = 0; queue < queues.size(); ++queue)
        if (taken[queue] < queues[queue].Order.size()
            && (!lowest.has_value() || nextHeight(queue) < nextHeight(*lowest)))
            lowest = queue;
    return lowest;
}
} // namespace

void OrderDecalsOfQueues(std::span<const SortedMeshLayer> queues, std::vector<DecalStretch>& stretches,
                         std::vector<uint32_t>& taken)
{
    stretches.clear();
    taken.assign(queues.size(), 0);
    while (const std::optional<uint32_t> queue = QueueOfLowestDecal(queues, taken))
    {
        if (stretches.empty() || stretches.back().Queue != *queue)
            stretches.push_back({ .Queue = *queue, .First = taken[*queue], .Count = 0 });
        ++stretches.back().Count;
        ++taken[*queue];
    }
}

RenderQueueRun PartOfRunWithin(const RenderQueueRun& run, uint32_t first, uint32_t count)
{
    const uint32_t begin = std::max(run.First, first);
    const uint32_t end = std::min(run.First + run.Count, first + count);
    return { .First = begin, .Count = end > begin ? end - begin : 0 };
}

void RenderQueue::SortOpaque()
{
    OpaqueOrderIndices.resize(OpaqueItems.size());

    std::vector<std::pair<uint64_t, uint32_t>>& order = OpaqueSortScratch;
    order.clear();
    order.reserve(OpaqueItems.size());
    for (uint32_t i = 0; i < OpaqueItems.size(); ++i)
        order.emplace_back(OpaqueItems[i].SortKey, i);

    std::sort(order.begin(), order.end());

    for (size_t i = 0; i < order.size(); ++i)
        OpaqueOrderIndices[i] = order[i].second;

    MergeNeighboursIntoRuns(OpaqueItems, OpaqueOrderIndices, OpaqueRunList);
}
