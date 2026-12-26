// Which list a blended draw lands in, and what order it draws in.
//
// alpha_mode blend was parsed, validated, round-tripped, and given an editor
// field while rendering opaque -- the loader even warned about it on every
// load. The pass is classified at material load now, EmitMeshSections routes
// on it, and the order is decided per view because a host may replay one queue
// under several cameras: back-to-front is a property of the camera, and
// blending makes it a correctness property, not a state optimization.

#include <gtest/gtest.h>

#include <render/CameraProjection.h>
#include <render/EngineMaterialShaders.h>
#include <render/MaterialCache.h>
#include <render/MeshDrawInstance.h>
#include <render/pass/MeshForwardPass.h>
#include <render/RenderQueue.h>
#include <render/feature/BlendedMeshRenderFeature.h>

namespace
{

GpuStaticMesh MakeMesh()
{
    GpuStaticMesh mesh;
    StaticMeshSection section;
    section.MaterialSlot = 0;
    section.IndexCount = 3;
    mesh.Sections.push_back(section);
    return mesh;
}

// Alpha mode is what a material authors; the pass follows from it.
Material MakeMaterial(ShaderPassId pass)
{
    Material material;
    if (pass == ShaderPassId::ForwardTransparent)
        material.AlphaMode = MaterialAlphaMode::Blend;
    return material;
}

RenderQueueItem ItemAt(float x, float y, float z)
{
    RenderQueueItem item;
    item.WorldBounds = Aabb3d::FromCenterHalfExtent(Vec3d(x, y, z), Vec3d(0.5f, 0.5f, 0.5f));
    return item;
}

} // namespace

TEST(TransparentRouting, ABlendClassifiedMaterialLandsInTheTransparentList)
{
    MaterialCache materials;
    const MaterialHandle blend =
        materials.Create(MakeMaterial(ShaderPassId::ForwardTransparent));
    const GpuStaticMesh mesh = MakeMesh();
    const MaterialHandle slots[] = { blend };

    RenderQueue queue;
    MeshDrawInstance instance;
    ASSERT_EQ(EmitMeshSections(instance, mesh, slots, materials, queue), 1u);

    EXPECT_TRUE(queue.Opaque().empty());
    ASSERT_EQ(queue.Transparent().size(), 1u);
    EXPECT_EQ(queue.Transparent()[0].Pass, ShaderPassId::ForwardTransparent)
        << "the item must carry the pass it was routed by, or the sort key and "
           "stats misreport it";
}

TEST(TransparentRouting, AnOpaqueClassifiedMaterialStaysOutOfIt)
{
    MaterialCache materials;
    const MaterialHandle opaque = materials.Create(MakeMaterial(ShaderPassId::ForwardOpaque));
    const GpuStaticMesh mesh = MakeMesh();
    const MaterialHandle slots[] = { opaque };

    RenderQueue queue;
    MeshDrawInstance instance;
    ASSERT_EQ(EmitMeshSections(instance, mesh, slots, materials, queue), 1u);

    EXPECT_TRUE(queue.Transparent().empty());
    EXPECT_EQ(queue.Opaque().size(), 1u);
}

TEST(TransparentRouting, ResetForgetsTheTransparentList)
{
    RenderQueue queue;
    RenderQueueItem blended = ItemAt(0.0f, 0.0f, 0.0f);
    blended.Pass = ShaderPassId::ForwardTransparent;
    queue.Add(blended);
    queue.Reset();
    EXPECT_TRUE(queue.Transparent().empty());
}

TEST(TransparentOrder, DrawsTheFarthestItemFirst)
{
    const RenderQueueItem items[] = {
        ItemAt(0.0f, 0.0f, 1.0f),  // nearest to the camera below
        ItemAt(0.0f, 0.0f, 9.0f),  // farthest
        ItemAt(0.0f, 0.0f, 5.0f),
    };

    std::vector<uint32_t> order;
    std::vector<uint64_t> keys;
    BuildTransparentOrder(items, Vec3d(0.0f, 0.0f, 0.0f), order, keys);

    EXPECT_EQ(order, (std::vector<uint32_t>{ 1, 2, 0 }));
}

TEST(TransparentOrder, TheOrderBelongsToTheViewNotTheQueue)
{
    // The same two items from cameras on opposite sides: each view must put
    // the other item first. This is why the order is computed per Draw call
    // rather than baked at extraction -- the editor replays one queue under
    // four cameras.
    const RenderQueueItem items[] = {
        ItemAt(0.0f, 0.0f, 0.0f),
        ItemAt(0.0f, 0.0f, 10.0f),
    };

    std::vector<uint64_t> keys;
    std::vector<uint32_t> fromBelow;
    BuildTransparentOrder(items, Vec3d(0.0f, 0.0f, -5.0f), fromBelow, keys);
    std::vector<uint32_t> fromAbove;
    BuildTransparentOrder(items, Vec3d(0.0f, 0.0f, 15.0f), fromAbove, keys);

    EXPECT_EQ(fromBelow, (std::vector<uint32_t>{ 1, 0 }));
    EXPECT_EQ(fromAbove, (std::vector<uint32_t>{ 0, 1 }));
}

TEST(TransparentOrder, EquidistantItemsKeepTheirQueueOrder)
{
    // Two items at the same distance have no correct blend order; what they
    // must have is the same order every frame, or the image shimmers.
    const RenderQueueItem items[] = {
        ItemAt(3.0f, 0.0f, 0.0f),
        ItemAt(-3.0f, 0.0f, 0.0f),
        ItemAt(0.0f, 3.0f, 0.0f),
    };

    std::vector<uint32_t> order;
    std::vector<uint64_t> keys;
    BuildTransparentOrder(items, Vec3d(0.0f, 0.0f, 0.0f), order, keys);

    EXPECT_EQ(order, (std::vector<uint32_t>{ 0, 1, 2 }));
}

TEST(TransparentOrder, ReusesTheCallersScratchWithoutGrowingIt)
{
    const RenderQueueItem items[] = { ItemAt(0.0f, 0.0f, 1.0f) };

    // A previous, larger frame left capacity behind; this frame must clear the
    // stale entries and reuse the storage.
    std::vector<uint32_t> order{ 7, 8, 9 };
    std::vector<uint64_t> keys;
    BuildTransparentOrder(items, Vec3d(0.0f, 0.0f, 0.0f), order, keys);

    EXPECT_EQ(order, (std::vector<uint32_t>{ 0 }));
}

TEST(OverOpaquePipelineIndex, KeepsCullAndShadingAndNeverTheMaskBit)
{
    EXPECT_EQ(OverOpaquePipelineIndex(OpaquePipelineId::StandardLitBack), 0u);
    EXPECT_EQ(OverOpaquePipelineIndex(OpaquePipelineId::StandardLitDoubleSided), 1u);
    EXPECT_EQ(OverOpaquePipelineIndex(OpaquePipelineId::UnlitBack), 2u);
    EXPECT_EQ(OverOpaquePipelineIndex(OpaquePipelineId::UnlitDoubleSided), 3u);
    for (std::size_t id = 0; id < kOpaquePipelineCount; ++id)
        EXPECT_LT(OverOpaquePipelineIndex(static_cast<OpaquePipelineId>(id)),
                  kOverOpaquePipelineCount);
}

// Pass used to be stored on the material beside AlphaMode, set by the loader
// and trusted by everyone downstream. Nothing validated the pair, so a
// procedurally registered material could carry Blend with ForwardOpaque and
// get transparent blending sorted as opaque geometry. Deriving it removes the
// disagreement structurally; these pin the mapping that replaced it.
TEST(MaterialPassDerivation, BlendDrawsInTheTransparentPass)
{
    Material material;
    material.AlphaMode = MaterialAlphaMode::Blend;
    EXPECT_EQ(ResolveMaterialPass(material), ShaderPassId::ForwardTransparent);
}

TEST(MaterialPassDerivation, OpaqueAndMaskShareTheForwardPass)
{
    Material opaque;
    EXPECT_EQ(ResolveMaterialPass(opaque), ShaderPassId::ForwardOpaque);

    Material masked;
    masked.AlphaMode = MaterialAlphaMode::Mask;
    // Mask cuts fragments in the shader and writes depth like opaque geometry,
    // so it shares the pass and differs only in pipeline.
    EXPECT_EQ(ResolveMaterialPass(masked), ShaderPassId::ForwardOpaque);
    EXPECT_NE(SelectOpaquePipeline(masked), SelectOpaquePipeline(opaque));
}

// What is mirrored is drawn from the copy of the scene, so without that there is none of it either.
TEST(BlendedSceneReads, AreHeldToTheViewsTunables)
{
    constexpr SceneReads all{ .Depth = true, .Color = true, .Mirrored = true };
    struct Case
    {
        bool CopiesSceneColor;
        bool MirrorsSceneOnScreen;
        SceneReads Allowed;
    };
    for (const Case& c : { Case{ true, true, all },
                           Case{ true, false, { .Depth = true, .Color = true } },
                           Case{ false, true, { .Depth = true } } })
    {
        RenderViewFrame view;
        view.Camera.Projection = MakeVulkanPerspective(1.0f, 1.0f, 0.1f, 100.0f);
        view.CopiesSceneColor = c.CopiesSceneColor;
        view.MirrorsSceneOnScreen = c.MirrorsSceneOnScreen;
        EXPECT_EQ(AllowedSceneReads(all, view), c.Allowed) << c.CopiesSceneColor << c.MirrorsSceneOnScreen;
        EXPECT_FALSE(AllowedSceneReads({}, view).Any());
    }
}

// The search follows a ray to where it vanishes on screen, and without perspective it never does.
TEST(BlendedSceneReads, MirrorNothingOnScreenWithoutPerspective)
{
    RenderViewFrame view;
    view.MirrorsSceneOnScreen = true;
    view.Camera.Projection = MakeVulkanOrthographic(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 100.0f);
    EXPECT_EQ(AllowedSceneReads({ .Depth = true, .Color = true, .Mirrored = true }, view),
              (SceneReads{ .Depth = true, .Color = true }));
}

// The scene is drawn in two scopes instead of one, and copied, only on a frame that reads it.
TEST(BlendedSceneReads, AreWhatTheShadersOfTheItemsInViewRead)
{
    MaterialShaderCatalog shaders;
    RegisterEngineMaterialShaders(shaders);
    MaterialCache materials;
    materials.UseShaders(shaders);
    Material glass = MakeMaterial(ShaderPassId::ForwardTransparent);
    Material water = glass;
    water.Shader = shaders.Find(kFluidSurfaceShaderName);

    RenderQueue queue;
    RenderLightSet lights;
    const auto add = [&](const Material& material) {
        RenderQueueItem item = ItemAt(0.0f, 0.0f, 0.0f);
        item.DrawWith(materials.Create(material), material);
        queue.Add(item);
    };
    EXPECT_FALSE(MeshForwardPass::BlendedReadsOfScene(queue, materials, lights).Any());
    add(glass);
    EXPECT_FALSE(MeshForwardPass::BlendedReadsOfScene(queue, materials, lights).Any());
    add(water);
    EXPECT_EQ(MeshForwardPass::BlendedReadsOfScene(queue, materials, lights),
              (SceneReads{ .Depth = true, .Color = true, .Mirrored = true }));

#ifdef SENCHA_ENABLE_RENDER_PROFILING
    lights.DebugView = RenderDebugView::WorldNormals;
    EXPECT_FALSE(MeshForwardPass::BlendedReadsOfScene(queue, materials, lights).Any())
        << "a debug view writes depth, so it cannot draw over depth that is being read";
#endif
}
