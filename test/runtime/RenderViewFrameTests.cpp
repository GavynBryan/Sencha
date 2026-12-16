#include <render/RenderViewFrame.h>
#include <render/RenderViewRecords.h>

#include <array>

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

// The drawn-particle budget is the frame's: the main view fills first and each
// linked view takes what the views before it left.
TEST(RenderViewFrame, ParticleBudgetIsFilledByTheMainViewFirst)
{
    std::array<RenderViewFrame, 3> views;
    views[0].Particles.Instances.resize(60);
    views[0].Particles.MeshInstances.resize(5);
    views[1].Particles.Instances.resize(30);

    const auto left = [&](ParticleBudgets budget, std::size_t earlier) {
        for (const RenderViewFrame& view : std::span<const RenderViewFrame>(views).first(earlier))
            budget = ParticleBudgetsLeft(budget, view);
        return budget;
    };
    EXPECT_EQ(left({ 100, 8 }, 1).Instances, 40u);
    EXPECT_EQ(left({ 100, 8 }, 2).Instances, 10u);
    EXPECT_EQ(left({ 80, 8 }, 2).Instances, 0u);
    EXPECT_EQ(left({ 100, 8 }, 0).Instances, 100u);
    EXPECT_EQ(left({ 100, 8 }, 2).MeshInstances, 3u);
    EXPECT_EQ(left({ 100, 4 }, 1).MeshInstances, 0u);
}

TEST(RenderViewRecords, LinkedStorageIsMadeByTheFirstLinkedViewAndKept)
{
    RenderViewRecords views;
    const RenderViewFrame* main = &views.Main();
    views.Reset();
    EXPECT_EQ(views.Count(), 1u);
    EXPECT_TRUE(views.Linked().empty());
    EXPECT_FALSE(views.HoldsLinkedStorage());

    RenderViewFrame* first = &views.AddLinked();
    EXPECT_TRUE(views.HoldsLinkedStorage());
    EXPECT_EQ(&views[1], first);
    EXPECT_EQ(&views[kMainRenderView], main) << "features bind the main record once";
    for (std::uint32_t view = 1; view < kMaxLinkedViews; ++view)
        (void)views.AddLinked();
    EXPECT_EQ(views.Count(), kMaxRenderViews);
    EXPECT_EQ(&views[1], first);

    first->FlatApertures.emplace_back();
    views.Reset();
    EXPECT_EQ(views.Count(), 1u);
    EXPECT_EQ(&views.AddLinked(), first) << "a later frame reuses the storage";
    EXPECT_TRUE(first->FlatApertures.empty());
}
