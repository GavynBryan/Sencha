// A first-person walker's own body through a link, frame by frame: its eye never
// meets the body it stands in, and still sees the body wherever else it shows.

#include "WalkedLink.h"

#include <camera/CameraExclusion.h>
#include <camera/PresentedFrame.h>
#include <core/logging/LoggingProvider.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/RenderViewExtraction.h>
#include <render/extract/StraddlingMeshes.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <span>

using namespace walked_link;

namespace
{
constexpr int kFramesPerTick = 8;
constexpr float kSpeed = 3.0f;
constexpr float kBehind = 6.0f;

// The walker's body is the only mesh, so a queue holds its images and nothing else.
struct FirstPersonWalk
{
    LoggingProvider Logging;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets{ &Materials };
    WalkedLink Walk;
    StraddlingMeshTable Straddling;
    RenderViewExtraction Extraction;
    LinkedViewFrame State;
    std::array<RenderViewFrame, kMaxRenderViews> Views;
    PresentedFrame Presented;

    explicit FirstPersonWalk(float startInFront)
        : Walk(startInFront, BehindTheWalker(kBehind))
    {
        GpuStaticMesh mesh;
        mesh.LocalBounds = Aabb3d(Vec3d(-0.3f, -0.9f, -0.3f), Vec3d(0.3f, 0.9f, 0.3f));
        mesh.Sections.push_back({ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 });
        const std::array<MaterialHandle, 1> slots{ Materials.Create(Material{}) };
        StaticMeshComponent body;
        body.Mesh = Meshes.Adopt("body", mesh);
        body.Materials = MaterialSets.Acquire(slots);
        Walk.Zones.Entities().AddComponent(Walk.Pawn, body);
        Walk.Zones.Entities().AddComponent(Walk.Camera, CameraExclusion{ Walk.Pawn });
    }

    const RenderQueue& MainQueue() const { return Views[kMainRenderView].Queue; }
    bool IsStraddling() const { return !Straddling.Empty(); }

    // What one end of the link shows this frame, or null when it has no view.
    const RenderQueue* Through(DockSide near) const
    {
        for (const LinkedView& view : State.Views())
            if (view.Key == LinkedViewKey{ kDoor, near })
                return &Views[view.Record].Queue;
        return nullptr;
    }
    const RenderQueue* ThroughTheEntry() const { return Through(DockSide::A); }

    void ExcludeNothing() { Walk.Zones.Entities().RemoveComponent<CameraExclusion>(Walk.Camera); }

    // Holds the eye `eye` from the walker's centre, in the walker's frame.
    void HoldEye(const Transform3f& eye)
    {
        World& world = Walk.Zones.Entities();
        world.TryGet<LocalTransform>(Walk.Camera)->Value = eye;
        world.TryGet<WorldTransform>(Walk.Camera)->Value = world.TryGet<WorldTransform>(Walk.Pawn)->Value * eye;
    }

    void Draw(double alpha)
    {
        const World& world = Walk.Zones.Entities();
        StoragePartitionSet visible;
        visible.Add(PersistentStoragePartition);
        visible.Add(Walk.Door().PartitionA);
        for (RenderViewFrame& view : Views)
            view.Reset();
        Presented = ResolvePresentedFrame(world, Walk.Camera, RenderExtent{ 1280, 720 },
                                          PresentationTime{ .Alpha = alpha, .FrameIndex = 1 });
        RenderViewFrame& main = Views[kMainRenderView];
        ASSERT_TRUE(CameraRenderDataSystem::Build(Presented, world, main.Camera));
        main.DirectionProjection = main.Camera.Projection;
        const std::array<ResolvedLink, 1> links{ Walk.Door() };
        const RenderExtractCaches caches{ Meshes, Materials, MaterialSets };
        Straddling.Build(world, links, visible, Meshes, nullptr, alpha);
        Extraction.ExtractQueue(world, visible, caches, alpha, main, nullptr, nullptr, &Straddling);
        (void)Extraction.ExtractLinkedViews(LinkedViewExtractInputs{ .Entities = world,
                                                                     .Active = links,
                                                                     .Caches = caches,
                                                                     .InterpolationAlpha = alpha,
                                                                     .Extent = RenderExtent{ 1280, 720 },
                                                                     .Straddling = &Straddling },
                                            Views, State, nullptr);
    }

    template <typename Check>
    void EachFrameOfTick(Check&& check)
    {
        Walk.Tick(kSpeed);
        for (int frame = 0; frame < kFramesPerTick; ++frame)
        {
            Draw((frame + 0.5) / kFramesPerTick);
            check();
        }
    }
};

float ZOf(const RenderQueueItem& item)
{
    return item.WorldMatrix[2][3];
}
} // namespace

TEST(FirstPersonThroughLink, TheApertureWalkedIntoShowsTheBodyFromAfarAndNeverItsCarriedHalf)
{
    FirstPersonWalk scene(0.9f);
    int whole = 0;
    int straddling = 0;
    while (true)
    {
        // The last tick's frames cross part way through, so they belong to the next test.
        const float reach = scene.Walk.Centre().Z + kSpeed * kTickSeconds;
        if (reach >= 0.0f)
            break;
        scene.EachFrameOfTick([&] {
            const RenderQueue* seen = scene.ThroughTheEntry();
            ASSERT_NE(seen, nullptr);
            ASSERT_EQ(seen->Opaque().size(), 1u) << "walker at " << scene.Walk.Centre().Z;
            EXPECT_LT(std::abs(ZOf(seen->Opaque()[0]) - scene.Walk.Centre().Z), kSpeed * kTickSeconds)
                << "the body where it stands, seen from behind";
            EXPECT_TRUE(scene.MainQueue().Opaque().empty());
            ++(scene.IsStraddling() ? straddling : whole);
        });
        if (HasFatalFailure())
            return;
    }
    EXPECT_GT(whole, 0);
    EXPECT_GT(straddling, 0);
}

TEST(FirstPersonThroughLink, OnceAcrossTheEyeSeesItsOwnTrailingHalfInTheEntryAndNotTheHalfItStandsIn)
{
    FirstPersonWalk scene(0.2f);
    while (scene.Walk.Serial() == 0)
        scene.Walk.Tick(kSpeed);
    int trailing = 0;
    int clear = 0;
    for (int tick = 0; tick < 12; ++tick)
    {
        scene.EachFrameOfTick([&] {
            const std::vector<RenderQueueItem>& drawn = scene.MainQueue().Opaque();
            if (!scene.IsStraddling())
            {
                ++clear;
                EXPECT_TRUE(drawn.empty());
                return;
            }
            ++trailing;
            ASSERT_EQ(drawn.size(), 1u) << "walker at " << scene.Walk.Centre().Z;
            EXPECT_NEAR(ZOf(drawn[0]), scene.Walk.Centre().Z + kBehind, kSpeed * kTickSeconds)
                << "in the entry, six metres ahead";
        });
        if (HasFatalFailure())
            return;
    }
    EXPECT_GT(trailing, 0);
    EXPECT_GT(clear, 0);
}

TEST(FirstPersonThroughLink, AnEyeAheadOfItsBodyLookingBackSeesTheCarriedHalfAndNotTheBodyItStandsIn)
{
    FirstPersonWalk scene(0.1f);
    // Thirty centimetres ahead of the walker, past the entry, turned back toward the room.
    scene.HoldEye(Transform3f{ Vec3d(0.0f, 0.5f, 0.3f), Quatf::Identity(), Vec3d::One() });
    scene.Walk.Capture();
    scene.Draw(1.0);
    if (HasFatalFailure())
        return;

    ASSERT_EQ(scene.Walk.Serial(), 0u) << "the body has not crossed";
    ASSERT_TRUE(scene.IsStraddling());
    ASSERT_EQ(scene.Presented.View.CarriedThrough, kDoor);
    ASSERT_EQ(scene.Presented.View.CarriedOutOf, DockSide::B);
    EXPECT_TRUE(scene.MainQueue().Opaque().empty()) << "the eye stands in the carried half";

    const RenderQueue* back = scene.Through(DockSide::B);
    ASSERT_NE(back, nullptr) << "the exit the eye came out of is in front of it";
    ASSERT_EQ(back->Opaque().size(), 1u) << "the body around the camera stays hidden";
    EXPECT_NEAR(ZOf(back->Opaque()[0]), scene.Walk.Centre().Z - kBehind, 1.0e-3f)
        << "the half carried out of the exit, six metres down the room";
}

TEST(FirstPersonThroughLink, ACameraExcludingNothingDrawsEveryImageInTheMainViewAndTheEntry)
{
    FirstPersonWalk scene(0.9f);
    scene.ExcludeNothing();
    int whole = 0;
    int straddling = 0;
    while (scene.Walk.Centre().Z + kSpeed * kTickSeconds < 0.0f)
    {
        scene.EachFrameOfTick([&] {
            const float home = scene.Walk.Centre().Z;
            ASSERT_EQ(scene.MainQueue().Opaque().size(), 1u) << "walker at " << home;
            EXPECT_LT(std::abs(ZOf(scene.MainQueue().Opaque()[0]) - home), kSpeed * kTickSeconds);

            const RenderQueue* seen = scene.ThroughTheEntry();
            ASSERT_NE(seen, nullptr);
            const bool halves = scene.IsStraddling();
            ASSERT_EQ(seen->Opaque().size(), halves ? 2u : 1u) << "walker at " << home;
            bool standing = false;
            bool carried = false;
            for (const RenderQueueItem& item : seen->Opaque())
            {
                standing |= std::abs(ZOf(item) - home) < kSpeed * kTickSeconds;
                carried |= std::abs(ZOf(item) - (home - kBehind)) < kSpeed * kTickSeconds;
            }
            EXPECT_TRUE(standing) << "the body where it stands";
            EXPECT_EQ(carried, halves) << "the half carried out of the far end";
            ++(halves ? straddling : whole);
        });
        if (HasFatalFailure())
            return;
    }
    EXPECT_GT(whole, 0);
    EXPECT_GT(straddling, 0);
}
