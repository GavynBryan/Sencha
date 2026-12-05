#include "AllocationCounter.h"

#include <core/logging/LoggingProvider.h>
#include <render/LinkedViewFrame.h>
#include <render/MaterialCache.h>
#include <render/RenderViewFrame.h>
#include <render/feature/LinkedViewCompositeFeature.h>
#include <render/feature/LinkedViewRenderFeature.h>
#include <render/feature/MeshRenderFeature.h>
#include <render/pass/LightBindings.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <gtest/gtest.h>

#include <array>
#include <memory>

// The zero-link frame through both features, without a device: a frame whose
// extraction chose no view and drew nothing flat creates no target, declares no
// composition view, opens no scope, takes no scratch and allocates nothing. Every
// device call is behind a view existing, so reaching one here would dereference
// the null backend.
TEST(LinkedViewFeatures, WithNoLinksNeitherFeatureRecordsOrAllocates)
{
    LoggingProvider logging;
    StaticMeshCache meshes(logging, GpuBuffers{});
    MaterialCache materials;
    std::array<RenderViewFrame, kMaxRenderViews> views;
    RenderViewFrame& main = views[kMainRenderView];
    MeshRenderFeature mesh(main.Queue, meshes, materials, main.Camera, main.Lights,
                           std::make_shared<LightBindings>());
    LinkedViewFrame state;
    LinkedViewRenderFeature offscreen(state, views, mesh, meshes, materials, nullptr);
    LinkedViewCompositeFeature composite(state, main.Camera);

    RenderFrame offscreenFrame;
    offscreenFrame.Phase = RenderPhase::Offscreen;
    RenderFrame sceneFrame;
    sceneFrame.Phase = RenderPhase::MainColor;
    const auto frame = [&] {
        state.BeginFrame();
        offscreen.OnDraw(offscreenFrame);
        composite.OnDraw(sceneFrame);
    };
    const std::size_t before = AllocationCount();
    for (int repeat = 0; repeat < 3; ++repeat)
        frame();
    EXPECT_EQ(AllocationCount(), before);
    EXPECT_TRUE(state.HeldLastFrame().empty());
    EXPECT_EQ(state.DroppedCount(), 0u);
}
