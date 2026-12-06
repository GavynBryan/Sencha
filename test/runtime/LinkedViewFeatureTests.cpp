#include "AllocationCounter.h"

#include <app/DefaultRenderPipeline.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <render/LinkedViewFrame.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/RenderViewFrame.h>
#include <render/extract/RenderViewExtraction.h>
#include <render/feature/LinkedViewCompositeFeature.h>
#include <render/feature/LinkedViewRenderFeature.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <gtest/gtest.h>

#include <array>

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
    std::array<RenderViewFrame, kMaxRenderViews> views;
    RenderViewFrame& main = views[kMainRenderView];
    LinkedViewFrame state;
    RenderViewExtraction extraction;
    LinkedViewRenderFeature offscreen(state, views);
    LinkedViewCompositeFeature composite(state, main);
    RenderFrame offscreenFrame;
    offscreenFrame.Phase = RenderPhase::Offscreen;
    RenderFrame sceneFrame;
    sceneFrame.Phase = RenderPhase::MainColor;

    const auto frame = [&] {
        const std::size_t active = extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{ .Entities = world,
                                     .Caches = RenderExtractCaches{ meshes, materials, materialSets },
                                     .Extent = RenderExtent{ 1280, 720 } },
            views, state, nullptr);
        EXPECT_EQ(active, 1u);
        offscreen.OnDraw(offscreenFrame);
        composite.OnDraw(sceneFrame);
    };
    const std::size_t before = AllocationCount();
    for (int repeat = 0; repeat < 3; ++repeat)
        frame();
    EXPECT_EQ(AllocationCount(), before);
    EXPECT_TRUE(state.Views().empty());
    EXPECT_TRUE(main.FlatApertures.empty());
    EXPECT_EQ(state.DroppedCount(), 0u);
}

// The pipeline's wrapper reads no cvar, cache or resource when the world
// resolves no links: with no asset stores set, reaching for one would
// dereference null.
TEST(LinkedViewFeatures, TheWrapperBuildsNoInputsForAWorldWithNoLinks)
{
    DefaultRenderPipeline pipeline;
    World world;
    const StoragePartitionSet visible;
    pipeline.ExtractLinkedViews(world, 1.0, RenderExtent{ 1280, 720 }, visible);
    const std::size_t before = AllocationCount();
    for (int repeat = 0; repeat < 3; ++repeat)
        pipeline.ExtractLinkedViews(world, 1.0, RenderExtent{ 1280, 720 }, visible);
    EXPECT_EQ(AllocationCount(), before);
    EXPECT_EQ(pipeline.ViewCount(), 1u);
}
