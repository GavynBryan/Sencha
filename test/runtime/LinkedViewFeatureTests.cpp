#include "AllocationCounter.h"
#include "CapturedLog.h"
#include "LinkedViewTestScene.h"

#include <app/DefaultRenderPipeline.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/Renderer.h>
#include <profiling/RenderInstrumentation.h>
#include <profiling/RenderStats.h>
#include <render/FrameComposition.h>
#include <render/LinkedViewDrawPlan.h>
#include <render/LinkedViewFrame.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PointLightComponent.h>
#include <render/RenderViewFrame.h>
#include <render/extract/RenderViewExtraction.h>
#include <render/feature/LinkedViewCompositeFeature.h>
#include <render/feature/LinkedViewRenderFeature.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>


// The zero-link frame through linked-view extraction and both features, without
// a device: no view is chosen, no record is filled, no target is created, no
// composition view is declared, no scope opens, no scratch is asked for and
// nothing allocates. Every device call is behind a view existing, so reaching
// one here would dereference the null backend.
TEST(LinkedViewFeatures, WithNoLinksNothingIsExtractedRecordedOrAllocated)
{
    LoggingProvider logging;
    StaticMeshCache meshes(logging, GpuBuffers{});
    MaterialCache materials;
    MaterialSetCache materialSets;
    World world;
    world.RegisterComponent<WorldTransform>();
    world.RegisterComponent<PointLightComponent>();
    const EntityId light = world.CreateEntity(PersistentStoragePartition);
    world.AddComponent(light, WorldTransform{});
    world.AddComponent(light, PointLightComponent{});
    StoragePartitionSet visible;
    visible.Add(PersistentStoragePartition);
    RenderViewRecords views;
    LinkedViewFrame state;
    RenderViewExtraction extraction;
    LinkedViewRenderFeature offscreen(state, views);
    LinkedViewCompositeFeature composite(state, views.Main());
    RenderFrame offscreenFrame;
    offscreenFrame.Phase = RenderPhase::Offscreen;
    RenderFrame sceneFrame;
    sceneFrame.Phase = RenderPhase::MainColor;
    // The decision and declaration the offscreen feature makes, run over the empty frame.
    LinkedViewDrawPlan plan;
    FrameComposition composition;

    const auto frame = [&] {
        extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{ .Entities = world,
                                     .Caches = RenderExtractCaches{ meshes, materials, materialSets },
                                     .Extent = RenderExtent{ 1280, 720 },
                                     .Visible = &visible },
            views, state, nullptr);
        EXPECT_EQ(views.Count(), 1u);
        offscreen.OnDraw(offscreenFrame);
        composite.OnDraw(sceneFrame);
        composition.Clear();
        plan.Decide(state.Views(), ScratchRoom{}, ScratchNeed{}, {}, LinkedViewTargetSource{});
        plan.Declare(state.Views(), views, {}, composition);
    };
    const std::size_t before = AllocationCount();
    for (int repeat = 0; repeat < 3; ++repeat)
        frame();
    EXPECT_EQ(AllocationCount(), before);
    EXPECT_TRUE(state.Views().empty());
    EXPECT_FALSE(views.HoldsLinkedStorage());
    EXPECT_TRUE(views.Main().FlatApertures.empty());
    EXPECT_EQ(views.Main().Lights.LightImageCount, 0u);
    EXPECT_EQ(extraction.LightImagesExtracted().Candidates, 0u);
    EXPECT_EQ(state.DroppedCount(), 0u);
    EXPECT_EQ(state.RequestCounts().DepthLimited, 0u);
    EXPECT_EQ(state.RequestCounts().BelowArea, 0u);
    EXPECT_TRUE(state.HeldLastFrame().empty());
    EXPECT_TRUE(composition.Resolve().empty()) << "no view declared";
}

// The wall under a surface is cut away, so a surface the pass cannot draw leaves a hole: counted in the
// frame's stats and logged once when a run of such frames starts and once when it ends. A frame whose
// target has no extent draws no surface.
TEST(LinkedViewFeatures, SurfacesThatAreNotDrawnAreCountedAndLoggedOnceAtEachEnd)
{
    LoggingProvider logging;
    CapturedLog& logged = logging.AddSink<CapturedLog>();
    RenderStats stats;
    const RenderInstrumentation instrumentation{ .Stats = &stats };
    const RendererServices backend{ .Logging = &logging };
    RenderViewRecords views;
    LinkedViewFrame state;
    LinkedViewCompositeFeature composite(state, views.Main());
    RenderFeatureServices services;
    services.Logging = &logging;
    services.Instrumentation = &instrumentation;
    services.Backend = &backend;
    ASSERT_TRUE(composite.Setup(services));

    FrameContext context;
    RenderFrame frame;
    frame.Backend = &context;
    views.Main().FlatApertures = { LinkedViewTestScene::Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f),
                                   LinkedViewTestScene::Aperture(Vec3d{ 3.0f, 1.5f, 0.0f }, 180.0f) };
    for (int repeat = 0; repeat < 3; ++repeat)
    {
        stats = RenderStats{};
        composite.OnDraw(frame);
        EXPECT_EQ(stats.LinkedSurfacesMissing, 2u);
    }
    EXPECT_EQ(logged.Count("Linked view surfaces not drawn"), 1u);

    views.Main().FlatApertures.clear();
    for (int repeat = 0; repeat < 3; ++repeat)
    {
        stats = RenderStats{};
        composite.OnDraw(frame);
        EXPECT_EQ(stats.LinkedSurfacesMissing, 0u);
    }
    EXPECT_EQ(logged.Count("Linked view surfaces not drawn"), 1u);
    EXPECT_EQ(logged.Count("Linked view surfaces are all drawn again after 3 frames that missed 6 in all"), 1u);
}

// The pipeline's wrapper reads no cvar, cache or resource when the world
// resolves no links: with no asset stores set, reaching for one would
// dereference null.
TEST(LinkedViewFeatures, TheWrapperBuildsNoInputsForAWorldWithNoLinks)
{
    DefaultRenderPipeline pipeline;
    World world;
    pipeline.ExtractLinkedViews(world, {}, 1.0, RenderExtent{ 1280, 720 });
    const std::size_t before = AllocationCount();
    for (int repeat = 0; repeat < 3; ++repeat)
        pipeline.ExtractLinkedViews(world, {}, 1.0, RenderExtent{ 1280, 720 });
    EXPECT_EQ(AllocationCount(), before);
    EXPECT_EQ(pipeline.ViewCount(), 1u);
    EXPECT_FALSE(pipeline.HoldsLinkedViewStorage());
}

TEST(LinkedViewSurfacePipeline, ClampsDepthOnlyInTheMainView)
{
    const GraphicsPipelineDesc main = LinkedViewSurfacePipelineState(LinkedViewSurfaceNearPlane::Clamp);
    const GraphicsPipelineDesc linked = LinkedViewSurfacePipelineState(LinkedViewSurfaceNearPlane::Clip);
    EXPECT_TRUE(main.DepthClamp);
    EXPECT_FALSE(linked.DepthClamp);
    for (const GraphicsPipelineDesc& desc : { main, linked })
    {
        EXPECT_TRUE(desc.DepthTest);
        EXPECT_TRUE(desc.DepthWrite);
        EXPECT_EQ(desc.DepthCompare, kNearestWins);
        EXPECT_FALSE(desc.DepthBiasEnable) << "the surface wins no depth it does not have";
        EXPECT_EQ(desc.CullMode, static_cast<VkCullModeFlags>(VK_CULL_MODE_BACK_BIT));
        EXPECT_EQ(desc.FrontFace, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    }
}

TEST(LinkedViewSurfacePipeline, AnOrdinaryPipelineIsClipped)
{
    EXPECT_FALSE(GraphicsPipelineDesc{}.DepthClamp);
}
