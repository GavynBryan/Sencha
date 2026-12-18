#include "AllocationCounter.h"

#include <app/DefaultRenderPipeline.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/VulkanFormat.h>
#include <math/Angle.h>
#include <render/CameraProjection.h>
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

#include <array>
#include <cmath>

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
        EXPECT_TRUE(desc.DepthBiasEnable);
        // The vertex shader adds the constant part, as a fraction of what rounds.
        EXPECT_EQ(desc.DepthBiasConstantAwayFromEye, 0.0f);
        EXPECT_EQ(desc.DepthBiasSlopeAwayFromEye, -LinkedViewSurfaceDepthBias::PixelSlopeFraction);
        EXPECT_EQ(desc.CullMode, static_cast<VkCullModeFlags>(VK_CULL_MODE_BACK_BIT));
        EXPECT_EQ(desc.FrontFace, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    }
    EXPECT_GT(LinkedViewSurfaceDepthBias::ArithmeticTermsFraction, 0.0f);
    EXPECT_GT(LinkedViewSurfaceDepthBias::PixelSlopeFraction, 0.0f);
}

TEST(LinkedViewSurfacePipeline, AnOrdinaryPipelineIsClipped)
{
    EXPECT_FALSE(GraphicsPipelineDesc{}.DepthClamp);
}

// How far in front of the surface's plane a point still has the surface's depth: what the
// surface hides. docs/renderer/linked-views.md, "The surface".
TEST(LinkedViewSurfaceDepthBias, HidesWhatStandsThisNearInFrontOfTheSurface)
{
    const Mat4 projection = MakeVulkanPerspective(ToRadians(70.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
    const auto clipZ = [&](double distance) { return projection[2][3] - projection[2][2] * distance; };
    // ClipDepthTermsSize, for a point on the view axis.
    const auto termsSize = [&](double distance) {
        return std::abs(projection[2][3]) + std::abs(projection[2][2] * distance);
    };

    struct Case
    {
        VkFormat Format;
        double Distance;
        double Millimetres;
    };
    for (const Case& c : { Case{ VK_FORMAT_D32_SFLOAT, 3.0, 0.0115 }, Case{ VK_FORMAT_D32_SFLOAT, 10.0, 0.0385 },
                           Case{ VK_FORMAT_D32_SFLOAT, 30.0, 0.118 }, Case{ VK_FORMAT_D32_SFLOAT, 100.0, 0.42 },
                           Case{ VK_FORMAT_D24_UNORM_S8_UINT, 3.0, 0.0544 },
                           Case{ VK_FORMAT_D24_UNORM_S8_UINT, 100.0, 48.1 } })
    {
        const double margin = LinkedViewSurfaceDepthBias::ArithmeticTermsFraction * termsSize(c.Distance)
                            + LinkedViewSurfaceDepthBias::FixedPointDepthSteps * FixedPointDepthStep(c.Format) * c.Distance;
        const double surfaceDepth = (clipZ(c.Distance) + margin) / c.Distance;
        const double hiddenTo = projection[2][3] / (surfaceDepth + projection[2][2]);
        EXPECT_NEAR((c.Distance - hiddenTo) * 1000.0, c.Millimetres, 0.03 * c.Millimetres) << c.Distance << " m";
    }
}
