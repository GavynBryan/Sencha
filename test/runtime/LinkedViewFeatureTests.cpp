#include "AllocationCounter.h"

#include <app/DefaultRenderPipeline.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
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
        EXPECT_EQ(desc.DepthCompare, VK_COMPARE_OP_LESS_OR_EQUAL);
        EXPECT_TRUE(desc.DepthBiasEnable);
        // The vertex shader adds LinkedViewSurfaceDepthBias::Constant; the rasterizer's would grow without bound.
        EXPECT_EQ(desc.DepthBiasConstant, 0.0f);
        EXPECT_EQ(desc.DepthBiasSlope, LinkedViewSurfaceDepthBias::Slope);
        EXPECT_EQ(desc.CullMode, static_cast<VkCullModeFlags>(VK_CULL_MODE_BACK_BIT));
        EXPECT_EQ(desc.FrontFace, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    }
    EXPECT_LT(LinkedViewSurfaceDepthBias::Constant, 0.0f);
    EXPECT_LT(LinkedViewSurfaceDepthBias::Slope, 0.0f);
}

TEST(LinkedViewSurfacePipeline, AnOrdinaryPipelineIsClipped)
{
    EXPECT_FALSE(GraphicsPipelineDesc{}.DepthClamp);
}

// The margin the bias buys: how far in front of a coplanar surface a point's depth
// still equals the surface's biased depth. docs/renderer/linked-views.md, "The surface".
TEST(LinkedViewSurfaceDepthBias, TheConstantMarginFollowsTheDepthFunction)
{
    constexpr double near = 0.1;
    constexpr double far = 1000.0;
    const Mat4 projection = MakeVulkanPerspective(ToRadians(70.0f), 16.0f / 9.0f, static_cast<float>(near),
                                                  static_cast<float>(far));
    const auto depthAt = [&](double distance) {
        const double clipZ = projection[2][2] * -distance + projection[2][3];
        const double clipW = projection[3][2] * -distance;
        return clipZ / clipW;
    };
    const double bias = -static_cast<double>(LinkedViewSurfaceDepthBias::Constant) * std::ldexp(1.0, -24);

    struct Case
    {
        double Distance;
        double MarginMillimetres;
    };
    for (const Case& c : { Case{ 3.0, 0.043 }, Case{ 10.0, 0.48 }, Case{ 30.0, 4.3 }, Case{ 100.0, 48.0 } })
    {
        const double margin = bias * c.Distance * c.Distance * (far - near) / (far * near);
        EXPECT_NEAR(margin * 1000.0, c.MarginMillimetres, 0.03 * c.MarginMillimetres) << c.Distance;
        EXPECT_NEAR(depthAt(c.Distance) - depthAt(c.Distance - margin), bias, 0.03 * bias) << c.Distance;
    }
}
