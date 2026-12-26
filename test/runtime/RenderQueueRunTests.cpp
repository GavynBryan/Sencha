#include <gtest/gtest.h>

#include <render/RenderQueue.h>

namespace
{
    RenderQueueItem MakeItem(std::uint32_t lightmapIndex, const Vec4& scaleBias)
    {
        RenderQueueItem item{};
        item.Mesh = StaticMeshHandle{ 1, 1 };
        item.Material = MaterialHandle{ 1, 1 };
        item.LightmapTextureIndex = lightmapIndex;
        item.LightmapScaleBias = scaleBias;
        return item;
    }
}

TEST(RenderQueueRuns, ScaleBiasVariesWithinOneRun)
{
    // Per-instance data never splits a run: three placements with distinct
    // atlas rects still collapse into one instanced draw.
    RenderQueue queue;
    queue.Add(MakeItem(7, Vec4{ 0.1f, 0.1f, 0.0f, 0.0f }));
    queue.Add(MakeItem(7, Vec4{ 0.1f, 0.1f, 0.5f, 0.0f }));
    queue.Add(MakeItem(7, Vec4{ 0.1f, 0.1f, 0.0f, 0.5f }));
    queue.Sort();

    ASSERT_EQ(queue.SortedOpaque().Runs.size(), 1u);
    EXPECT_EQ(queue.SortedOpaque().Runs[0].Count, 3u);
}

TEST(RenderQueueRuns, DifferentAtlasIndicesSplitRuns)
{
    // The atlas index rides a per-draw push constant, so the same mesh
    // resident in two zones (two atlases) must not share a run.
    RenderQueue queue;
    queue.Add(MakeItem(7, Vec4{ 1, 1, 0, 0 }));
    queue.Add(MakeItem(9, Vec4{ 1, 1, 0, 0 }));
    queue.Add(MakeItem(7, Vec4{ 1, 1, 0, 0 }));
    queue.Sort();

    // Sorting is by sort key (which ignores the index), so equal-keyed items
    // stay adjacent; the field-equality merge must still split them.
    std::uint32_t totalRuns = static_cast<std::uint32_t>(queue.SortedOpaque().Runs.size());
    EXPECT_GE(totalRuns, 2u);
    std::uint32_t totalItems = 0;
    for (const RenderQueueRun& run : queue.SortedOpaque().Runs)
        totalItems += run.Count;
    EXPECT_EQ(totalItems, 3u);
}

TEST(RenderQueueRuns, DifferentSkinnedMeshesNeverMergeIntoOneRun)
{
    // Skinned items carry a null static handle, so the static-mesh equality
    // that splits every other pair is blind to them: two different skinned
    // meshes with the same material and pipeline agree on every static field.
    // Only the skinned handle in the run-merge identity keeps them apart --
    // merged, one of them would draw with the other's geometry.
    RenderQueueItem first;
    first.SkinnedMesh = SkinnedMeshHandle{ 7, 1 };
    RenderQueueItem second;
    second.SkinnedMesh = SkinnedMeshHandle{ 8, 1 };

    RenderQueue queue;
    queue.Add(first);
    queue.Add(second);
    queue.Sort();

    ASSERT_EQ(queue.SortedOpaque().Runs.size(), 2u)
        << "two different skinned meshes collapsed into one instanced draw";
}

TEST(RenderQueueRuns, PosedSkinnedInstancesNeverMerge)
{
    // Two entities sharing one skinned mesh pose independently: each draws
    // from its own posed vertex buffer, so merging them into one instanced
    // draw would render both with whichever pose won. Their pose slots are
    // the only difference, and that alone must split the run.
    RenderQueue queue;
    for (std::uint32_t slot = 0; slot < 2; ++slot)
    {
        RenderQueueItem item{};
        item.SkinnedMesh = SkinnedMeshHandle{ 4, 1 };
        item.Material = MaterialHandle{ 1, 1 };
        item.PoseSlot = slot;
        queue.Add(item);
    }
    queue.Sort();
    EXPECT_EQ(queue.SortedOpaque().Runs.size(), 2u);

    // Unposed skinned items (no pose produced this frame) share rest
    // geometry and still merge, which is the pre-pose behavior.
    RenderQueue rest;
    for (std::uint32_t i = 0; i < 2; ++i)
    {
        RenderQueueItem item{};
        item.SkinnedMesh = SkinnedMeshHandle{ 4, 1 };
        item.Material = MaterialHandle{ 1, 1 };
        rest.Add(item);
    }
    rest.Sort();
    ASSERT_EQ(rest.SortedOpaque().Runs.size(), 1u);
    EXPECT_EQ(rest.SortedOpaque().Runs[0].Count, 2u);
}

TEST(RenderQueueRuns, InterleavedPlacementsOfTwoMeshesCollapseToOneRunPerMeshAndMaterial)
{
    // The editor emits brush pieces entity by entity, alternating a source
    // mesh and its mirrored copy, each with two material sections. The sort
    // key orders material, mesh and section above depth, so however the
    // placements interleave, every placement of one mesh under one material is
    // one instanced run.
    RenderQueue queue;
    const StaticMeshHandle meshes[] = { StaticMeshHandle{ 3, 1 }, StaticMeshHandle{ 4, 1 } };
    const MaterialHandle materials[] = { MaterialHandle{ 5, 1 }, MaterialHandle{ 6, 1 } };
    for (std::uint32_t placement = 0; placement < 50; ++placement)
    {
        for (std::uint32_t section = 0; section < 2; ++section)
        {
            RenderQueueItem item{};
            item.Mesh = meshes[placement % 2];
            item.Material = materials[section];
            item.SectionIndex = section;
            item.CameraDepth = static_cast<float>(placement) * 3.0f + static_cast<float>(section);
            queue.Add(item);
        }
    }
    queue.Sort();

    ASSERT_EQ(queue.SortedOpaque().Runs.size(), 4u);
    for (const RenderQueueRun& run : queue.SortedOpaque().Runs)
        EXPECT_EQ(run.Count, 25u);
}

namespace
{
    RenderQueueItem HalfOf(std::uint32_t materialSlot, bool clipped)
    {
        RenderQueueItem item{};
        item.Mesh = StaticMeshHandle{ 1, 1 };
        item.Material = MaterialHandle{ materialSlot, 1 };
        if (clipped)
            item.ClipPlane = Plane::FromNormalAndPoint(Vec3d{ 0.0f, 0.0f, 1.0f }, Vec3d::Zero());
        return item;
    }

    constexpr std::uint64_t kClippedBit = 1ull << 52;
}

TEST(RenderQueueRuns, AClippedItemNeverMergesIntoAnUnclippedRun)
{
    RenderQueue queue;
    for (const bool clipped : { false, true, false, true, true })
        queue.Add(HalfOf(5, clipped));
    queue.Sort();

    ASSERT_EQ(queue.SortedOpaque().Runs.size(), 2u);
    for (const RenderQueueRun& run : queue.SortedOpaque().Runs)
    {
        const bool leadClipped = queue.Opaque()[queue.SortedOpaque().Order[run.First]].ClipPlane.has_value();
        for (std::uint32_t i = 0; i < run.Count; ++i)
            EXPECT_EQ(queue.Opaque()[queue.SortedOpaque().Order[run.First + i]].ClipPlane.has_value(), leadClipped);
    }
    EXPECT_EQ(queue.SortedOpaque().Runs[0].Count + queue.SortedOpaque().Runs[1].Count, 5u);
}

TEST(RenderQueueRuns, ClippedItemsWithDifferentPlanesMergeIntoOneRun)
{
    RenderQueueItem near = HalfOf(5, true);
    RenderQueueItem far = HalfOf(5, true);
    far.ClipPlane = Plane::FromNormalAndPoint(Vec3d{ 1.0f, 0.0f, 0.0f }, Vec3d{ 4.0f, 0.0f, 0.0f });

    RenderQueue queue;
    queue.Add(near);
    queue.Add(far);
    queue.Sort();

    ASSERT_EQ(queue.SortedOpaque().Runs.size(), 1u);
    EXPECT_EQ(queue.SortedOpaque().Runs[0].Count, 2u);
}

TEST(RenderQueueSortKey, TheClippedBitSitsAboveTheMaterialAndBelowThePipeline)
{
    const std::uint64_t unclipped = BuildOpaqueSortKey(HalfOf(5, false));
    const std::uint64_t clipped = BuildOpaqueSortKey(HalfOf(5, true));
    EXPECT_EQ(clipped, unclipped | kClippedBit);

    // Every unclipped item of the pipeline sorts before every clipped one, whatever its material.
    EXPECT_LT(BuildOpaqueSortKey(HalfOf(0xFFF, false)), BuildOpaqueSortKey(HalfOf(0, true)));

    RenderQueueItem otherPipeline = HalfOf(5, false);
    otherPipeline.Pipeline = OpaquePipelineId::UnlitDoubleSided;
    EXPECT_GT(BuildOpaqueSortKey(otherPipeline), clipped);
}

TEST(RenderQueueSortKey, AMaterialPastTheTwelveBitFieldNeverReachesTheBitsAboveIt)
{
    constexpr std::uint32_t kPast = 0x1000;
    for (const bool clipped : { false, true })
    {
        const std::uint64_t base = BuildOpaqueSortKey(HalfOf(0, clipped));
        EXPECT_EQ(BuildOpaqueSortKey(HalfOf(kPast, clipped)) >> 52, base >> 52);
        EXPECT_EQ(BuildOpaqueSortKey(HalfOf(0xFFFFF, clipped)) >> 52, base >> 52);
    }
}

TEST(RenderQueueRuns, MaterialsSharingATruncatedSortKeyStillDrawInSeparateRuns)
{
    // Slots 0 and 0x1000 sort alike, so they interleave; runs are built from the items' own
    // fields, so no run holds both.
    RenderQueue queue;
    for (const std::uint32_t slot : { 0u, 0x1000u, 0u, 0x1000u })
        queue.Add(HalfOf(slot, false));
    queue.Sort();

    std::uint32_t covered = 0;
    for (const RenderQueueRun& run : queue.SortedOpaque().Runs)
    {
        const MaterialHandle lead = queue.Opaque()[queue.SortedOpaque().Order[run.First]].Material;
        for (std::uint32_t i = 0; i < run.Count; ++i)
            EXPECT_EQ(queue.Opaque()[queue.SortedOpaque().Order[run.First + i]].Material, lead);
        covered += run.Count;
    }
    EXPECT_EQ(covered, 4u);
}

TEST(RenderQueueRuns, OnlyMeshesOfOneTintDrawTogether)
{
    RenderQueue queue;
    for (const std::uint32_t covering : { 0u, 0xFF0000FFu, 0u, 0xFF0000FFu, 0xFF00FF00u })
    {
        RenderQueueItem item = HalfOf(5, false);
        item.Tint.Covering = covering;
        item.CameraDepth = static_cast<float>(covering & 0xFFu);
        queue.Add(item);
    }
    queue.Sort();

    std::uint32_t drawn = 0;
    for (const RenderQueueRun& run : queue.SortedOpaque().Runs)
    {
        const PackedMeshTint lead = queue.Opaque()[queue.SortedOpaque().Order[run.First]].Tint;
        for (std::uint32_t i = 0; i < run.Count; ++i)
            EXPECT_EQ(queue.Opaque()[queue.SortedOpaque().Order[run.First + i]].Tint, lead);
        drawn += run.Count;
    }
    EXPECT_EQ(drawn, 5u);
    EXPECT_GE(queue.SortedOpaque().Runs.size(), 3u);
}

TEST(RenderQueueRuns, MeshesSweptUnlikeDrawApart)
{
    RenderQueue queue;
    for (const float amount : { 0.0f, 0.0f, 0.5f, 0.75f })
    {
        RenderQueueItem item = HalfOf(5, false);
        item.Sweep = amount > 0.0f ? Vec4{ 1.0f, 2.0f, 3.0f, amount } : Vec4{};
        queue.Add(item);
    }
    queue.Sort();
    EXPECT_EQ(queue.SortedOpaque().Runs.size(), 3u);
}
