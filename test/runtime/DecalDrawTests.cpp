#include "../support/CapturedLog.h"

// Decals without a GPU: their order in a queue, what leaves them out, their pipeline state and the
// frame scratch they may take.

#include <core/logging/LoggingProvider.h>
#include <graphics/FrameScratchRing.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/RenderFrameHealth.h>
#include <graphics/UndrawnDecalLog.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <render/MaterialCache.h>
#include <render/MeshDrawInstance.h>
#include <render/RenderLight.h>
#include <render/RenderQueue.h>
#include <render/ShadowCasterSet.h>
#include <render/StaticMeshComponent.h>
#include <render/ViewScratchNeeds.h>
#include <render/extract/ShadowCasterExtractionSystem.h>
#include <render/outline/OutlineContributions.h>
#include <render/outline/OutlineFrame.h>
#include <render/pass/MeshForwardPass.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <numeric>
#include <optional>
#include <span>
#include <vector>

namespace
{
RenderQueueItem Decal(std::int32_t order, std::uint32_t mesh, std::uint32_t section = 0)
{
    RenderQueueItem item;
    item.Pass = ShaderPassId::ForwardDecal;
    item.Mesh = StaticMeshHandle{ mesh, 1 };
    item.SectionIndex = section;
    item.DecalOrder = order;
    return item;
}

std::vector<std::uint32_t> DrawOrderOf(const std::vector<RenderQueueItem>& decals)
{
    RenderQueue queue;
    for (const RenderQueueItem& decal : decals)
        queue.Add(decal);
    queue.Sort();
    const std::span<const std::uint32_t> order = queue.SortedDecals().Order;
    return { order.begin(), order.end() };
}

Material DecalMaterial()
{
    Material material;
    material.AlphaMode = MaterialAlphaMode::Decal;
    return material;
}

GpuStaticMesh WallWithADecalSection()
{
    GpuStaticMesh mesh;
    mesh.Sections.push_back({ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 });
    mesh.Sections.push_back({ .IndexOffset = 3, .IndexCount = 3, .MaterialSlot = 1 });
    return mesh;
}
}

TEST(DecalOrder, IsTheAuthoredOrderThenMeshAndSectionThenArrival)
{
    EXPECT_EQ(DrawOrderOf({ Decal(2, 1), Decal(-1, 9), Decal(0, 5) }), (std::vector<std::uint32_t>{ 1, 2, 0 }));
    EXPECT_EQ(DrawOrderOf({ Decal(0, 7), Decal(0, 3, 1), Decal(0, 3, 0) }), (std::vector<std::uint32_t>{ 2, 1, 0 }));
    EXPECT_EQ(DrawOrderOf({ Decal(0, 3), Decal(0, 3), Decal(0, 3) }), (std::vector<std::uint32_t>{ 0, 1, 2 }));
}

TEST(DecalOrder, NeitherDistanceNorMaterialChangesWhatLiesOnTop)
{
    RenderQueueItem under = Decal(0, 3);
    RenderQueueItem over = Decal(0, 4);
    for (const float underDepth : { 1.0f, 50.0f })
        for (const std::uint32_t underMaterial : { 1u, 90u })
        {
            under.CameraDepth = underDepth;
            under.Material = MaterialHandle{ underMaterial, 1 };
            over.CameraDepth = 10.0f;
            over.Material = MaterialHandle{ 40, 1 };
            EXPECT_EQ(DrawOrderOf({ over, under }), (std::vector<std::uint32_t>{ 1, 0 }));
        }
}

TEST(DecalOrder, NeighboursAlikeShareADrawAndOneBetweenThemSplitsIt)
{
    RenderQueue queue;
    queue.Add(Decal(0, 3));
    queue.Add(Decal(1, 3));
    queue.Sort();
    ASSERT_EQ(queue.SortedDecals().Runs.size(), 1u) << "a draw's instances blend in the order they are given";
    EXPECT_EQ(queue.SortedDecals().Runs[0].Count, 2u);

    queue.Reset();
    queue.Add(Decal(0, 3));
    queue.Add(Decal(1, 8));
    queue.Add(Decal(2, 3));
    queue.Sort();
    EXPECT_EQ(queue.SortedDecals().Runs.size(), 3u);
    EXPECT_TRUE(std::ranges::equal(queue.SortedDecals().Order, std::vector<std::uint32_t>{ 0, 1, 2 }));
}

TEST(DecalOrder, HoldsAcrossTheQueuesOfOneView)
{
    RenderQueue brushes;
    RenderQueue props;
    for (const std::int32_t order : { 0, 1, 5 })
        brushes.Add(Decal(order, 3));
    for (const std::int32_t order : { 1, 2, 9 })
        props.Add(Decal(order, 7));
    brushes.Sort();
    props.Sort();
    const SortedMeshLayer queues[] = { brushes.SortedDecals(), props.SortedDecals() };

    std::vector<DecalStretch> stretches;
    std::vector<std::uint32_t> taken;
    OrderDecalsOfQueues(queues, stretches, taken);
    EXPECT_EQ(stretches, (std::vector<DecalStretch>{ { .Queue = 0, .First = 0, .Count = 2 },
                                                     { .Queue = 1, .First = 0, .Count = 2 },
                                                     { .Queue = 0, .First = 2, .Count = 1 },
                                                     { .Queue = 1, .First = 2, .Count = 1 } }));

    OrderDecalsOfQueues({ queues, 1 }, stretches, taken);
    EXPECT_EQ(stretches, (std::vector<DecalStretch>{ { .Queue = 0, .First = 0, .Count = 3 } }))
        << "one queue alone draws in one go";
}

TEST(DecalOrder, ARunIsCutWhereAnotherQueuesDecalComesBetween)
{
    const RenderQueueRun run{ .First = 2, .Count = 4 };
    struct Case
    {
        std::uint32_t First, Count, DrawnFirst, DrawnCount;
    };
    for (const Case& c : { Case{ 0, 3, 2, 1 }, Case{ 3, 2, 3, 2 }, Case{ 5, 9, 5, 1 }, Case{ 0, 9, 2, 4 } })
    {
        const RenderQueueRun drawn = PartOfRunWithin(run, c.First, c.Count);
        EXPECT_EQ(drawn.First, c.DrawnFirst);
        EXPECT_EQ(drawn.Count, c.DrawnCount);
    }
    EXPECT_EQ(PartOfRunWithin(run, 0, 2).Count, 0u);
    EXPECT_EQ(PartOfRunWithin(run, 6, 2).Count, 0u);
}

TEST(DecalMaterials, ASectionThatWearsOneIsADecalOfItsMeshsOrder)
{
    MaterialCache materials;
    const MaterialHandle slots[] = { materials.Create(Material{}), materials.Create(DecalMaterial()) };
    RenderQueue queue;
    MeshDrawInstance instance;
    instance.DecalOrder = 6;
    ASSERT_EQ(EmitMeshSections(instance, WallWithADecalSection(), slots, materials, queue), 2u);

    EXPECT_EQ(queue.Opaque().size(), 1u);
    EXPECT_TRUE(queue.Transparent().empty());
    ASSERT_EQ(queue.Decals().size(), 1u);
    EXPECT_EQ(queue.Decals()[0].SectionIndex, 1u);
    EXPECT_EQ(queue.Decals()[0].DecalOrder, 6);
    EXPECT_EQ(queue.Decals()[0].Pass, ShaderPassId::ForwardDecal);

    queue.Reset();
    EXPECT_TRUE(queue.Decals().empty());
}

TEST(DecalMaterials, OneCastsNoShadowWhateverItsFlagSays)
{
    MaterialCache materials;
    const std::vector<MaterialHandle> slots{ materials.Create(Material{}), materials.Create(DecalMaterial()) };
    ShadowCasterSet casters;
    StaticMeshComponent wall;
    wall.Mesh = StaticMeshHandle{ 2, 1 };
    AppendShadowCasters(wall, WallWithADecalSection(), slots, materials, Mat4::Identity(), casters);
    ASSERT_EQ(casters.Items.size(), 1u);
    EXPECT_EQ(casters.Items[0].SectionIndex, 0u);
}

TEST(DecalMaterials, AnOutlineLeavesThemOut)
{
    World entities;
    const OutlineStyleId style = RegisterOutlineStyle(entities, "style", OutlineStyleDesc{});
    const EntityId wall = entities.CreateEntity();
    const EntityId onlyDecal = entities.CreateEntity();
    for (const EntityId entity : { wall, onlyDecal })
        SetOutline(entities, entity, { .Owner = { .Writer = PresentationWriterId{ 1 }, .Holder = {} }, .Style = style });
    OutlineFrame frame;
    ExtractOutlines(entities, frame);
    frame.QueueFor(wall)->Add(RenderQueueItem{});
    frame.QueueFor(onlyDecal)->Add(Decal(0, 3));
    frame.Finish(Mat4::Identity());

    ASSERT_EQ(frame.DrawOrder.size(), 1u);
    EXPECT_EQ(frame.QueueFor(wall)->Opaque().size(), 1u);
    EXPECT_TRUE(frame.QueueFor(onlyDecal)->Decals().empty());
}

#ifdef SENCHA_ENABLE_RENDER_PROFILING
TEST(DecalMaterials, OfTheDebugViewsOnlyOverdrawCountsThem)
{
    RenderLightSet lights;
    EXPECT_TRUE(DrawsDecals(lights));
    lights.DebugView = RenderDebugView::Overdraw;
    EXPECT_TRUE(DrawsDecals(lights));
    for (const RenderDebugView view : { RenderDebugView::WorldNormals, RenderDebugView::LightComplexity, RenderDebugView::BakedAo })
    {
        lights.DebugView = view;
        EXPECT_FALSE(DrawsDecals(lights));
    }
}
#endif

TEST(DecalPipeline, IsPulledTowardTheEyeAndWritesNoDepth)
{
    const GraphicsPipelineDesc decal = MeshLayerPipelineState(MeshLayer::Decal, 0, {});
    const RasterDepthBias bias = RasterDepthBiasOf(decal);
    EXPECT_TRUE(decal.DepthBiasEnable);
    EXPECT_TRUE(IsNearerDepth(0.5f + bias.Constant, 0.5f));
    EXPECT_TRUE(IsNearerDepth(0.5f + bias.Slope, 0.5f));
    EXPECT_TRUE(decal.DepthTest);
    EXPECT_FALSE(decal.DepthWrite);
    for (const MeshLayer layer : { MeshLayer::Opaque, MeshLayer::Blended })
        EXPECT_FALSE(MeshLayerPipelineState(layer, 0, {}).DepthBiasEnable);
}

TEST(DecalPipeline, EachLayerMeetsWhatIsUnderItItsOwnWay)
{
    const auto composite = [](MeshLayer layer) -> std::optional<MaterialComposite> {
        for (const ShaderSpecializationConstant& constant :
             MeshLayerPipelineState(layer, 0, {}).FragmentSpecializationConstants)
            if (constant.Id == kMaterialCompositeConstant)
                return static_cast<MaterialComposite>(constant.Value);
        return std::nullopt;
    };
    EXPECT_EQ(composite(MeshLayer::Opaque), MaterialComposite::Opaque);
    EXPECT_EQ(composite(MeshLayer::Decal), MaterialComposite::Decal);
    EXPECT_EQ(composite(MeshLayer::Blended), MaterialComposite::Blended);
}

// The blended items ask after the decals, for a uniform block and their instances.
TEST(DecalsThatFit, StopWhereTheBlendedItemsRoomBegins)
{
    constexpr std::uint64_t uniformAlignment = 256;
    constexpr std::uint64_t instance = sizeof(MeshInstanceData);
    constexpr std::uint64_t vertex = GpuFrameScratch::kVertexAlignment;
    constexpr std::uint32_t decals = 100;
    constexpr std::uint64_t blendedItems = 40;
    const ScratchNeed blended = BlendedScratchNeed(blendedItems, uniformAlignment);
    const std::uint64_t blendedBytes = std::accumulate(blended.begin(), blended.end(), std::uint64_t{ 0 });
    struct Case
    {
        std::uint64_t Slice;
        std::uint32_t Drawn;
    };
    for (const Case& c : { Case{ blendedBytes + decals * instance, 100 }, Case{ blendedBytes + decals * instance - 1, 99 },
                           Case{ blendedBytes + instance, 1 }, Case{ blendedBytes + instance - 1, 0 },
                           Case{ blendedBytes, 0 } })
    {
        FrameScratchRing ring(1, c.Slice);
        ring.BeginFrame();
        const std::uint32_t drawn = DecalsThatFit(ring.Room(), blended, decals);
        EXPECT_EQ(drawn, c.Drawn) << c.Slice;
        (void)ring.AllocateElements(drawn, instance, vertex, PoolOf(ScratchTag::DecalInstanceData));
        EXPECT_TRUE(ring.Allocate(sizeof(MeshViewUniforms), uniformAlignment, PoolOf(ScratchTag::ForwardViewUniforms)).IsValid());
        EXPECT_EQ(ring.AllocateElements(blendedItems, instance, vertex, PoolOf(ScratchTag::ForwardInstanceData)).Bytes,
                  blendedItems * instance)
            << c.Slice;
    }
}

TEST(DecalsThatFit, AViewWithNothingBlendedLeavesNothingAside)
{
    EXPECT_EQ(BlendedScratchNeed(0, 256), ScratchNeed{});
    ScratchRoom room;
    room.SharedLeft = 5 * sizeof(MeshInstanceData);
    EXPECT_EQ(DecalsThatFit(room, {}, 3), 3u);
    EXPECT_EQ(DecalsThatFit(room, {}, 9), 5u);
    EXPECT_EQ(DecalsThatFit(room, {}, 0), 0u);
}

TEST(DecalFrameHealth, ADroppedDecalAloneIsLostWork)
{
    RenderFrameHealth health;
    EXPECT_FALSE(health.LostWork());
    health.DecalsDropped = 1;
    EXPECT_TRUE(health.LostWork());
    EXPECT_EQ(health.PassesSkipped, 0u);
    EXPECT_EQ(health.InstancesDropped, 0u);
}

TEST(DecalFrameHealth, ARunOfFramesThatLoseDecalsIsLoggedOnceAtEachEnd)
{
    LoggingProvider logging;
    const CapturedLog& logged = logging.AddSink<CapturedLog>();
    Logger& log = logging.GetLogger<UndrawnDecalLog>();
    UndrawnDecalLog undrawn;
    for (const std::uint32_t lost : { 0u, 3u, 4u, 2u, 0u, 0u })
        undrawn.EndFrame(lost, log);
    ASSERT_EQ(logged.Lines.size(), 2u);
    EXPECT_EQ(logged.Lines[0].Message, "Decals left undrawn: 3 this frame; counting until none are");
    EXPECT_EQ(logged.Lines[1].Message, "Decals are all drawn again after 3 frames that left out 9 in all");
}
