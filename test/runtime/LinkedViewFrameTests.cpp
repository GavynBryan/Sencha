#include "LinkedViewTestScene.h"

#include "AllocationCounter.h"

#include <graphics/FrameScratchRing.h>
#include <render/LinkedViewFrame.h>

#include <gtest/gtest.h>

using namespace LinkedViewTestScene;

namespace
{
LinkedViewRequest RequestFor(std::uint64_t link, DockSide near = DockSide::A)
{
    return LinkedViewRequest{ .Key = { LinkId{ link }, near }, .Near = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f) };
}

// The view uniform block as the forward pass takes it: 5712 bytes on a 256-byte boundary.
constexpr std::uint64_t kBlock = 5888;
constexpr std::uint64_t kAlignment = 256;

ScratchPoolBudgets MainViewFloor(std::uint64_t floor)
{
    ScratchPoolBudgets pools{};
    pools[static_cast<std::size_t>(ScratchPool::MainView)].Floor = floor;
    return pools;
}
} // namespace

TEST(LinkedViewScratch, AViewIsAdmittedOnlyWhenTheMainViewStillFitsAfterIt)
{
    const LinkedViewScratchNeed main{ .ViewUniformBytes = kBlock, .InstanceBytes = 8000 };
    const LinkedViewScratchNeed view{ .ViewUniformBytes = kBlock, .InstanceBytes = 2000 };
    EXPECT_TRUE(AdmitLinkedViewScratch(2 * kBlock, 10000, view, main));
    EXPECT_FALSE(AdmitLinkedViewScratch(2 * kBlock - 1, 10000, view, main));
    EXPECT_FALSE(AdmitLinkedViewScratch(2 * kBlock, 9999, view, main));
}

// The order the frame takes: linked views record before the main view, so each is
// admitted against what the main view and the views before it will take.
TEST(LinkedViewScratch, LinkedViewsNeverStarveTheMainViewsUniformBlock)
{
    // Room for the main view and two linked views in the floor, and almost no shared space.
    FrameScratchRing ring(1, 3 * kBlock + 512, MainViewFloor(3 * kBlock));
    ring.BeginFrame();
    const LinkedViewScratchNeed need{ .ViewUniformBytes = kBlock, .InstanceBytes = 0 };
    LinkedViewScratchNeed reserved = need;

    std::uint32_t admitted = 0;
    std::uint32_t dropped = 0;
    for (int view = 0; view < 4; ++view)
    {
        if (!AdmitLinkedViewScratch(ring.Available(ScratchPool::MainView, kAlignment), UINT64_MAX, need, reserved))
        {
            ++dropped;
            continue;
        }
        ASSERT_TRUE(ring.Allocate(kBlock, kAlignment, ScratchPool::MainView).IsValid());
        ++admitted;
    }
    EXPECT_EQ(admitted, 2u);
    EXPECT_EQ(dropped, 2u);
    EXPECT_TRUE(ring.Allocate(kBlock, kAlignment, ScratchPool::MainView).IsValid())
        << "the main view's block must survive every linked view admitted before it";
}

TEST(LinkedViewFrame, PastTheViewSlotsAViewIsRefused)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    for (std::uint32_t view = 0; view < kMaxLinkedViews; ++view)
        EXPECT_NE(frame.AddView(RequestFor(view + 1), 1 + view, PixelRect{}), nullptr);
    EXPECT_EQ(frame.AddView(RequestFor(99), 99, PixelRect{}), nullptr);
    EXPECT_EQ(frame.Views().size(), kMaxLinkedViews);
}

TEST(LinkedViewFrame, OnlyViewsThatDrewRankAsHeldNextFrame)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    frame.AddView(RequestFor(1), 1, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    frame.AddView(RequestFor(2), 2, PixelRect{})->Outcome = LinkedViewOutcome::NoTarget;
    frame.AddView(RequestFor(3, DockSide::B), 3, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    (void)frame.FinishRecording();

    frame.BeginFrame();
    const std::span<const LinkedViewKey> held = frame.HeldLastFrame();
    ASSERT_EQ(held.size(), 2u);
    EXPECT_EQ(held[0], (LinkedViewKey{ LinkId{ 1 }, DockSide::A }));
    EXPECT_EQ(held[1], (LinkedViewKey{ LinkId{ 3 }, DockSide::B }));
    EXPECT_TRUE(frame.Views().empty());
}

TEST(LinkedViewFrame, DroppingLogsOnceWhenItStartsAndOnceWhenItStops)
{
    LinkedViewFrame frame;
    const auto runFrame = [&](std::uint32_t overCap, bool targetFails) {
        frame.BeginFrame();
        frame.NoteRequests(1 + overCap, overCap);
        frame.AddView(RequestFor(1), 1, PixelRect{})->Outcome =
            targetFails ? LinkedViewOutcome::NoTarget : LinkedViewOutcome::Drawn;
        return frame.FinishRecording();
    };

    const LinkedViewDropReport quiet = runFrame(0, false);
    EXPECT_EQ(quiet.Dropped, 0u);
    EXPECT_FALSE(quiet.Started);
    EXPECT_FALSE(quiet.Ended.has_value());

    const LinkedViewDropReport first = runFrame(2, false);
    EXPECT_EQ(first.Dropped, 2u);
    EXPECT_TRUE(first.Started);
    const LinkedViewDropReport second = runFrame(0, true);
    EXPECT_EQ(second.Dropped, 1u);
    EXPECT_FALSE(second.Started);
    EXPECT_FALSE(second.Ended.has_value());

    const LinkedViewDropReport recovered = runFrame(0, false);
    EXPECT_FALSE(recovered.Started);
    ASSERT_TRUE(recovered.Ended.has_value());
    EXPECT_EQ(recovered.Ended->Periods, 2u);
    EXPECT_EQ(recovered.Ended->Failures, 3u);
    EXPECT_FALSE(runFrame(0, false).Ended.has_value());
}

TEST(LinkedViewFrame, DroppedCountsTheCapAndChosenViewsThatDidNotDraw)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    frame.NoteRequests(5, 2);
    frame.AddView(RequestFor(1), 1, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    frame.AddView(RequestFor(2), 2, PixelRect{})->Outcome = LinkedViewOutcome::NoScratch;
    frame.AddView(RequestFor(3), 3, PixelRect{});
    EXPECT_EQ(frame.RequestCount(), 5u);
    EXPECT_EQ(frame.DrawnCount(), 1u);
    EXPECT_EQ(frame.DroppedCount(), 4u);
}

TEST(LinkedViewFrame, ASteadyFrameAllocatesNothing)
{
    LinkedViewFrame frame;
    const auto fill = [&] {
        frame.BeginFrame();
        LinkedView* view = frame.AddView(RequestFor(1), 1, PixelRect{});
        frame.FlatIn(0).push_back(Aperture(Vec3d{ 1.0f, 1.0f, 1.0f }, 0.0f));
        frame.MainFlat().push_back(Aperture(Vec3d{ 2.0f, 1.0f, 1.0f }, 0.0f));
        view->Outcome = LinkedViewOutcome::Drawn;
        (void)frame.FinishRecording();
    };
    fill();
    const std::size_t before = AllocationCount();
    fill();
    fill();
    EXPECT_EQ(AllocationCount(), before);

    const std::size_t empty = AllocationCount();
    LinkedViewFrame unused;
    unused.BeginFrame();
    (void)unused.FinishRecording();
    EXPECT_EQ(AllocationCount(), empty);
}

TEST(LinkedViewSurface, IsTheRectangleWithABoxBehindItAndAFlatColour)
{
    const ApertureFrame frame = Aperture(Vec3d{ 2.0f, 1.5f, -3.0f }, 180.0f, Vec2d{ 1.0f, 2.0f });
    LinkedViewSurfaceLook look;
    look.Depth = 0.5f;
    look.FallbackColor = Vec3d(1.0f, 0.5f, 0.0f);
    const LinkedViewSurfaceInstance flat = MakeLinkedViewSurface(frame, look);
    EXPECT_EQ(flat.Target, kNoLinkedViewTarget);
    EXPECT_FLOAT_EQ(flat.Origin[0], 2.0f);
    // Behind the plane, against the front normal (+Z here), by the depth.
    EXPECT_NEAR(flat.Back[2], -0.5f, 1.0e-5f);
    EXPECT_NEAR(flat.Right[0], -1.0f, 1.0e-5f);
    EXPECT_NEAR(flat.Up[1], 2.0f, 1.0e-5f);
    EXPECT_EQ(flat.Color, 0xFF0080FFu);

    EXPECT_EQ(MakeLinkedViewSurface(frame, look, 17).Target, 17u);
}
