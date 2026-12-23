// Decals draw after every opaque surface of a view, in their authored order; they are cut at openings
// with the wall they lie on, and block no light.

#include <graphics/RenderFrameHealth.h>
#include <graphics/vulkan/DepthState.h>
#include <render/MaterialCache.h>
#include <render/MeshDrawInstance.h>
#include <render/RenderLight.h>
#include <render/RenderQueue.h>
#include <render/ShadowCasterSet.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/ShadowCasterExtractionSystem.h>
#include <render/outline/OutlineContributions.h>
#include <render/outline/OutlineFrame.h>

#include <gtest/gtest.h>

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
    return queue.DecalOrder();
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
    ASSERT_EQ(queue.DecalRuns().size(), 1u) << "a draw's instances blend in the order they are given";
    EXPECT_EQ(queue.DecalRuns()[0].Count, 2u);

    queue.Reset();
    queue.Add(Decal(0, 3));
    queue.Add(Decal(1, 8));
    queue.Add(Decal(2, 3));
    queue.Sort();
    EXPECT_EQ(queue.DecalRuns().size(), 3u);
    EXPECT_EQ(queue.DecalOrder(), (std::vector<std::uint32_t>{ 0, 1, 2 }));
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

TEST(DecalMaterials, TheBiasIsTowardTheEye)
{
    const float steps = -OverlayDepthBias::StepsTowardEye * kAwayFromEye;
    const float slope = -OverlayDepthBias::SlopeTowardEye * kAwayFromEye;
    EXPECT_TRUE(IsNearerDepth(0.5f + steps, 0.5f));
    EXPECT_TRUE(IsNearerDepth(0.5f + slope, 0.5f));
}

TEST(DecalMaterials, ALostOneIsLostWorkAndNotASkippedPass)
{
    RenderFrameHealth health;
    EXPECT_FALSE(health.LostWork());
    health.DecalsDropped = 1;
    EXPECT_TRUE(health.LostWork());
    EXPECT_EQ(health.PassesSkipped, 0u);
    EXPECT_EQ(health.InstancesDropped, 0u);
}
