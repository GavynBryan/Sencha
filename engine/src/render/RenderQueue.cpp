#include <render/RenderQueue.h>

#include <render/BackToFrontOrder.h>

#include <algorithm>
#include <cstring>

uint64_t BuildOpaqueSortKey(const RenderQueueItem& item)
{
    // Key layout (MSB -> LSB):
    // [8b pass][3b pipeline][1b clipped][12b material][20b mesh][4b section][16b depth]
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
         | (static_cast<uint64_t>(item.ClipPlane.has_value() ? 1u : 0u) << 52)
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
    ClippedItems = false;
    LinksActiveThisFrame = false;
}

void RenderQueue::AddTransparent(const RenderQueueItem& item)
{
    // No sort key: the opaque key exists to group state, and grouping is
    // exactly what a blended draw must never do at the cost of order.
    TransparentItems.push_back(item);
    ClippedItems = ClippedItems || item.ClipPlane.has_value();
}

void BuildTransparentOrder(std::span<const RenderQueueItem> items,
                           const Vec3d& viewPosition,
                           std::vector<uint32_t>& order,
                           std::vector<uint64_t>& keys)
{
    BuildBackToFrontOrder(static_cast<uint32_t>(items.size()), viewPosition,
                          [items](uint32_t index) { return items[index].WorldBounds.Center(); }, order, keys);
}

void RenderQueue::AddOpaque(const RenderQueueItem& item)
{
    OpaqueItems.push_back(item);
    OpaqueItems.back().SortKey = BuildOpaqueSortKey(OpaqueItems.back());
    ClippedItems = ClippedItems || item.ClipPlane.has_value();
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

    OpaqueRunList.clear();
    for (uint32_t i = 0; i < OpaqueOrderIndices.size(); ++i)
    {
        const RenderQueueItem& item = OpaqueItems[OpaqueOrderIndices[i]];
        if (!OpaqueRunList.empty())
        {
            const RenderQueueItem& head =
                OpaqueItems[OpaqueOrderIndices[OpaqueRunList.back().First]];
            if (item.Pipeline == head.Pipeline
                && item.Mesh == head.Mesh
                && item.SkinnedMesh == head.SkinnedMesh
                && item.PoseSlot == head.PoseSlot
                && item.SectionIndex == head.SectionIndex
                && item.Material == head.Material
                && item.Pass == head.Pass
                && item.ClipPlane.has_value() == head.ClipPlane.has_value()
                && item.LightmapTextureIndex == head.LightmapTextureIndex
                && item.AoTextureIndex == head.AoTextureIndex)
            {
                ++OpaqueRunList.back().Count;
                continue;
            }
        }
        OpaqueRunList.push_back(RenderQueueRun{ .First = i, .Count = 1 });
    }
}
