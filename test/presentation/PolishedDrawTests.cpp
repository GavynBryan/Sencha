// Which opaque surfaces are drawn a second time for what they mirror on screen, and on which frames that costs the
// copy of the scene it is read from.

#include <gtest/gtest.h>

#include <core/logging/LoggingProvider.h>
#include <render/CameraProjection.h>
#include <render/MaterialCache.h>
#include <render/MaterialShaderCatalog.h>
#include <render/RenderQueue.h>
#include <render/feature/PolishedMeshRenderFeature.h>
#include <shaders/kMeshForwardFragSpv.h>
#include <shaders/kMeshPolishedFragSpv.h>

namespace
{
constexpr std::span<const std::uint32_t> kShading{ kMeshForwardFragSpv, kMeshForwardFragSpvWordCount };
constexpr std::span<const std::uint32_t> kPolished{ kMeshPolishedFragSpv, kMeshPolishedFragSpvWordCount };
constexpr SceneReads kDepthAndColor{ .Depth = true, .Color = true };

Material OfRoughness(float roughness)
{
    Material material;
    material.RoughnessFactor = roughness;
    return material;
}

void AddTo(RenderQueue& queue, MaterialCache& materials, const Material& material)
{
    RenderQueueItem item;
    item.DrawWith(materials.Create(material), material);
    queue.Add(item);
}

RenderLightSet LightsOfARoom()
{
    RenderLightSet lights;
    lights.NeedsReflectionPipelines = true;
    return lights;
}
} // namespace

TEST(MayBePolished, OnlyALitOpaqueSurfaceThatIsNotKnownToBeRough)
{
    EXPECT_TRUE(MayBePolished(OfRoughness(0.0f)));
    EXPECT_FALSE(MayBePolished(OfRoughness(kRoughestPolished)));

    Material textured = OfRoughness(1.0f);
    textured.OrmTextureIndex = 3;
    EXPECT_TRUE(MayBePolished(textured)) << "a texture may be smooth in places";

    Material shaded = OfRoughness(1.0f);
    shaded.Shader = MaterialShaderId{ 1 };
    EXPECT_TRUE(MayBePolished(shaded)) << "a shader decides its own roughness";

    Material unlit = OfRoughness(0.0f);
    unlit.Shading = MaterialShading::Unlit;
    EXPECT_FALSE(MayBePolished(unlit));

    Material matte = OfRoughness(0.0f);
    matte.SpecularIntensity = 0.0f;
    EXPECT_FALSE(MayBePolished(matte));

    Material glass = shaded;
    glass.AlphaMode = MaterialAlphaMode::Blend;
    EXPECT_FALSE(MayBePolished(glass));
}

TEST(RenderQueuePolished, CountsTheItemsSinceReset)
{
    MaterialCache materials;
    RenderQueue queue;
    AddTo(queue, materials, OfRoughness(0.1f));
    AddTo(queue, materials, OfRoughness(0.9f));
    AddTo(queue, materials, OfRoughness(0.1f));
    EXPECT_EQ(queue.MayBePolishedCount(), 2u);
    queue.Reset();
    EXPECT_EQ(queue.MayBePolishedCount(), 0u);
}

TEST(PolishedSceneReads, OnlyWhereSomethingPolishedReflectsARoom)
{
    MaterialCache materials;
    RenderQueue queue;
    const auto reads = [&](const RenderLightSet& lights) {
        return MeshForwardPass::PolishedReadsOfScene(queue, materials, lights);
    };
    AddTo(queue, materials, OfRoughness(0.9f));
    EXPECT_FALSE(reads(LightsOfARoom()).Any());
    AddTo(queue, materials, OfRoughness(0.1f));
    EXPECT_EQ(reads(LightsOfARoom()), kDepthAndColor);
    EXPECT_FALSE(reads(RenderLightSet{}).Any()) << "there is no room whose picture it would replace";

#ifdef SENCHA_ENABLE_RENDER_PROFILING
    RenderLightSet debugging = LightsOfARoom();
    debugging.DebugView = RenderDebugView::WorldNormals;
    EXPECT_FALSE(reads(debugging).Any());
#endif
}

TEST(PolishedSceneReads, NothingForAShaderWithoutThatStage)
{
    MaterialShaderCatalog shaders;
    MaterialCache materials;
    materials.UseShaders(shaders);
    const auto readsOf = [&](MaterialShaderId shader) {
        Material material;
        material.Shader = shader;
        RenderQueue queue;
        AddTo(queue, materials, material);
        return MeshForwardPass::PolishedReadsOfScene(queue, materials, LightsOfARoom());
    };
    EXPECT_FALSE(readsOf(shaders.Register({ .Name = "plain", .FragmentSpirv = kShading })).Any());
    EXPECT_EQ(readsOf(shaders.Register({ .Name = "tiles", .FragmentSpirv = kShading, .PolishedFragmentSpirv = kPolished })),
              kDepthAndColor);
}

// Each of the three takes the copy of the scene away with it, and a frame that does not read it does not make it.
TEST(PolishedSceneReads, AreHeldToTheViewsTunablesAndProjection)
{
    const Mat4 perspective = MakeVulkanPerspective(1.0f, 1.0f, 0.1f, 100.0f);
    const Mat4 orthographic = MakeVulkanOrthographic(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 100.0f);
    struct Case
    {
        bool PolishedMirrorsSceneOnScreen;
        bool CopiesSceneColor;
        const Mat4& Projection;
        SceneReads Reads;
    };
    MaterialCache materials;
    LoggingProvider logging;
    StaticMeshCache meshes(logging, GpuBuffers{});
    for (const Case& c : { Case{ true, true, perspective, kDepthAndColor },
                           Case{ false, true, perspective, {} },
                           Case{ true, false, perspective, {} },
                           Case{ true, true, orthographic, {} } })
    {
        RenderViewFrame view;
        AddTo(view.Queue, materials, OfRoughness(0.1f));
        view.Lights = LightsOfARoom();
        view.PolishedMirrorsSceneOnScreen = c.PolishedMirrorsSceneOnScreen;
        view.CopiesSceneColor = c.CopiesSceneColor;
        view.Camera.Projection = c.Projection;
        MeshRenderFeature mesh(view, meshes, materials, nullptr);
        EXPECT_EQ(PolishedMeshRenderFeature(view, mesh).ReadsOfScene(), c.Reads)
            << c.PolishedMirrorsSceneOnScreen << c.CopiesSceneColor << HasPerspective(c.Projection);
    }
}
