#include <render/RenderViewFrame.h>

#include <gtest/gtest.h>

// What a frame that extracts nothing leaves in a view: empty outputs, no
// background through a stale camera, and the tunables the cvars last wrote.
TEST(RenderViewFrame, ResetEmptiesWhatExtractionFillsAndKeepsTheTunables)
{
    RenderViewFrame view;
    view.Lights.AmbientSky = Vec<3>(0.5f, 0.25f, 0.125f);
    view.Lights.DiffuseWrap = 0.75f;
    view.Lights.SkyEnabled = true;
    (void)view.Lights.Add(GpuLight{});
    view.Lights.SpotShadowCount = 2;
    view.Lights.PointShadowCount = 1;
    view.Queue.AddOpaque(RenderQueueItem{});
    view.Particles.Instances.resize(3);
    view.Particles.ParticlesOverBudget = 7;
    view.SpotShadowRequests.resize(2);
    view.PointShadowRequests.resize(1);
    view.LightCounts = LightExtractionCounts{ .FrustumCandidates = 9, .Packed = 4 };

    view.Reset();

    EXPECT_TRUE(view.Queue.Opaque().empty());
    EXPECT_EQ(view.Lights.Count, 0u);
    EXPECT_EQ(view.Lights.SpotShadowCount, 0u);
    EXPECT_EQ(view.Lights.PointShadowCount, 0u);
    EXPECT_FALSE(view.Lights.SkyEnabled);
    EXPECT_TRUE(view.Particles.Instances.empty());
    EXPECT_EQ(view.Particles.ParticlesOverBudget, 0u);
    EXPECT_TRUE(view.SpotShadowRequests.empty());
    EXPECT_TRUE(view.PointShadowRequests.empty());
    EXPECT_EQ(view.LightCounts.Packed, 0u);
    EXPECT_EQ(view.LightCounts.DroppedAtCap(), 0u);

    EXPECT_FLOAT_EQ(view.Lights.AmbientSky.X, 0.5f);
    EXPECT_FLOAT_EQ(view.Lights.DiffuseWrap, 0.75f);
}
