#include "LinkedViewTestScene.h"

#include "AllocationCounter.h"

#include <graphics/FrameScratchRing.h>
#include <graphics/GpuFrameScratch.h>
#include <render/LinkedViewFrame.h>
#include <render/feature/LinkedViewRenderFeature.h>

#include <array>

#include <gtest/gtest.h>

using namespace LinkedViewTestScene;

namespace
{
LinkedViewRequest RequestFor(std::uint64_t link, DockSide near = DockSide::A)
{
    const LinkedViewKey key{ LinkId{ link }, near };
    return LinkedViewRequest{ .Key = key, .Path = ExtendPath({}, key), .Near = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f) };
}

// The view uniform block as the forward pass takes it: 5712 bytes on a 256-byte boundary.
constexpr std::uint64_t kBlock = 5888;

ScratchPoolBudgets MainViewFloor(std::uint64_t floor)
{
    ScratchPoolBudgets pools{};
    pools[static_cast<std::size_t>(ScratchPool::MainView)].Floor = floor;
    return pools;
}
} // namespace

ScratchNeed Need(std::uint64_t mainView, std::uint64_t world, std::uint64_t optional)
{
    ScratchNeed need{};
    need[static_cast<std::size_t>(ScratchPool::MainView)] = mainView;
    need[static_cast<std::size_t>(ScratchPool::World)] = world;
    need[static_cast<std::size_t>(ScratchPool::Optional)] = optional;
    return need;
}

TEST(ScratchRoom, SharedSpaceIsCountedOnceAcrossPools)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = 100;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::World)] = 100;
    room.SharedLeft = 50;
    EXPECT_TRUE(FitsScratch(room, Need(100, 100, 50)));
    // Each pool alone would fit beside the shared 50; together they need 60 of it.
    EXPECT_FALSE(FitsScratch(room, Need(130, 130, 0)));
    EXPECT_TRUE(FitsScratch(room, Need(125, 125, 0)));
}

TEST(ScratchRoom, TheRingReportsWhatItsFloorsAndSharedSpaceStillHold)
{
    FrameScratchRing ring(1, 4096, MainViewFloor(1024));
    ring.BeginFrame();
    ASSERT_TRUE(ring.Allocate(512, 256, ScratchPool::MainView).IsValid());
    ASSERT_TRUE(ring.Allocate(1024, 256, ScratchPool::Optional).IsValid());
    const ScratchRoom room = ring.Room();
    EXPECT_EQ(room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)], 512u);
    EXPECT_EQ(room.SharedLeft, 4096u - 1024u - 1024u);
}

// Linked views record before the main view: each is admitted beside the whole
// of the main view and of every view admitted before it, and sheds its own
// optional work before the main view loses any.
TEST(LinkedViewScratch, ViewsAreAdmittedBesideTheMainViewAndTheViewsBeforeThem)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = 3 * kBlock;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::World)] = 8000;
    room.SharedLeft = 6000;
    const ScratchNeed main = Need(kBlock, 6000, 3000);
    const std::array<LinkedViewScratchNeeds, 4> views{ {
        { .Essential = Need(kBlock, 1000, 0), .Optional = Need(0, 0, 2000) },
        // Fits alone; beside the first view's optional work it does not, so it sheds its own.
        { .Essential = Need(kBlock, 1000, 0), .Optional = Need(0, 0, 1500) },
        // No uniform block left in the floor or the shared space beside the three before it.
        { .Essential = Need(kBlock, 0, 0), .Optional = Need(0, 0, 0) },
        { .Essential = Need(0, 500, 0), .Optional = Need(0, 0, 0) },
    } };
    std::array<LinkedViewAdmission, 4> admitted{};
    AdmitLinkedViews(room, main, views, {}, admitted);
    EXPECT_EQ(admitted[0], LinkedViewAdmission::Whole);
    EXPECT_EQ(admitted[1], LinkedViewAdmission::WithoutOptional);
    EXPECT_EQ(admitted[2], LinkedViewAdmission::Dropped);
    EXPECT_EQ(admitted[3], LinkedViewAdmission::Whole);

    // Whatever was admitted, the main view's whole need still fits after it.
    ScratchNeed taken = main;
    for (std::size_t view = 0; view < views.size(); ++view)
    {
        if (admitted[view] != LinkedViewAdmission::Dropped)
            taken = CombinedNeed(taken, views[view].Essential);
        if (admitted[view] == LinkedViewAdmission::Whole)
            taken = CombinedNeed(taken, views[view].Optional);
    }
    EXPECT_TRUE(FitsScratch(room, taken));
}

// A view seen inside another shows on that view's surface: when the view it is seen
// in is dropped or sheds its surfaces, it has nowhere to show and takes no scratch,
// so the views after it keep the room.
TEST(LinkedViewScratch, AViewInsideOneNotAdmittedWholeIsDroppedWithoutTakingScratch)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = 3 * kBlock;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::World)] = 3000;
    room.SharedLeft = 0;
    const ScratchNeed main = Need(kBlock, 1000, 0);
    const std::array<LinkedViewScratchNeeds, 5> views{ {
        // No optional room at all: drawn without its surfaces.
        { .Essential = Need(kBlock, 1000, 0), .Optional = Need(0, 0, 100) },
        // Inside the first; would take the last block the third needs.
        { .Essential = Need(kBlock, 1000, 0) },
        { .Essential = Need(kBlock, 1000, 0) },
        // Inside the third, which is whole.
        { .Essential = Need(0, 0, 0) },
        // Inside the second, which was dropped.
        { .Essential = Need(0, 0, 0) },
    } };
    const std::array<std::size_t, 5> parents{ kNoLinkedViewSlot, 0, kNoLinkedViewSlot, 2, 1 };
    std::array<LinkedViewAdmission, 5> admitted{};
    AdmitLinkedViews(room, main, views, parents, admitted);
    EXPECT_EQ(admitted[0], LinkedViewAdmission::WithoutOptional);
    EXPECT_EQ(admitted[1], LinkedViewAdmission::Dropped);
    EXPECT_EQ(admitted[2], LinkedViewAdmission::Whole) << "the dropped view took none of the room";
    EXPECT_EQ(admitted[3], LinkedViewAdmission::Whole);
    EXPECT_EQ(admitted[4], LinkedViewAdmission::Dropped);

    // A parent named after its child is never one.
    const std::array<std::size_t, 2> backwards{ 1, kNoLinkedViewSlot };
    std::array<LinkedViewAdmission, 2> refused{};
    AdmitLinkedViews(room, main, std::span(views).first(2), backwards, refused);
    EXPECT_EQ(refused[0], LinkedViewAdmission::Dropped);
}

TEST(LinkedViewScratch, AMainViewThatFillsTheSliceAdmitsNoView)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = kBlock;
    room.SharedLeft = 0;
    const std::array<LinkedViewScratchNeeds, 1> views{ { { .Essential = Need(kBlock, 0, 0) } } };
    std::array<LinkedViewAdmission, 1> admitted{};
    AdmitLinkedViews(room, Need(kBlock, 0, 0), views, {}, admitted);
    EXPECT_EQ(admitted[0], LinkedViewAdmission::Dropped);
}

// The ring pads a uniform block up to its alignment from wherever the streams
// before it ended, and charges the padding to the block's pool: a need that
// leaves it out admits a view the main view's block then cannot follow.
TEST(LinkedViewScratch, ASliceWithinTheUniformPaddingOfFullStillLeavesTheMainViewItsBlock)
{
    constexpr std::uint64_t uniformAlignment = 256;
    constexpr std::uint64_t streamBytes = GpuFrameScratch::kVertexAlignment;
    constexpr std::uint64_t padding = uniformAlignment - GpuFrameScratch::kVertexAlignment;
    const RenderViewFrame empty;
    const LinkedViewScratchNeeds needs = ScratchNeedsOf(empty, 0, uniformAlignment);
    const std::size_t mainViewPool = static_cast<std::size_t>(ScratchPool::MainView);
    const std::uint64_t block = needs.Essential[mainViewPool] - padding;
    ASSERT_EQ(block % uniformAlignment, 0u);

    struct Case
    {
        std::uint64_t Slice;
        LinkedViewAdmission Admission;
    };
    const std::uint64_t padded = streamBytes + 2 * (block + padding);
    for (const Case& slice : { Case{ padded - 1, LinkedViewAdmission::Dropped },
                               Case{ padded, LinkedViewAdmission::Whole },
                               Case{ uniformAlignment + 2 * block - streamBytes, LinkedViewAdmission::Dropped } })
    {
        FrameScratchRing ring(1, slice.Slice);
        ring.BeginFrame();
        ASSERT_TRUE(ring.Allocate(streamBytes, GpuFrameScratch::kVertexAlignment).IsValid());
        std::array<LinkedViewAdmission, 1> admitted{};
        AdmitLinkedViews(ring.Room(), CombinedNeed(needs.Essential, needs.Optional),
                         std::array<LinkedViewScratchNeeds, 1>{ needs }, {}, admitted);
        EXPECT_EQ(admitted[0], slice.Admission) << "slice " << slice.Slice;
        if (admitted[0] != LinkedViewAdmission::Dropped)
        {
            EXPECT_TRUE(ring.Allocate(block, uniformAlignment, ScratchPool::MainView).IsValid());
        }
        EXPECT_TRUE(ring.Allocate(block, uniformAlignment, ScratchPool::MainView).IsValid())
            << "the main view starved at slice " << slice.Slice;
    }
}

TEST(LinkedViewFrame, PastTheViewSlotsAViewIsRefused)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    for (std::uint32_t view = 0; view < kMaxLinkedViews; ++view)
        EXPECT_NE(frame.AddView(RequestFor(view + 1), 1 + view, kMainRenderView, PixelRect{}), nullptr);
    EXPECT_EQ(frame.AddView(RequestFor(99), 99, kMainRenderView, PixelRect{}), nullptr);
    EXPECT_EQ(frame.Views().size(), kMaxLinkedViews);
}

TEST(LinkedViewFrame, OnlyViewsThatDrewRankAsHeldNextFrame)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    frame.AddView(RequestFor(1), 1, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    frame.AddView(RequestFor(2), 2, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoTarget;
    frame.AddView(RequestFor(3, DockSide::B), 3, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    (void)frame.FinishRecording();

    frame.BeginFrame();
    const std::span<const LinkedViewPath> held = frame.HeldLastFrame();
    ASSERT_EQ(held.size(), 2u);
    EXPECT_EQ(held[0], RequestFor(1).Path);
    EXPECT_EQ(held[1], RequestFor(3, DockSide::B).Path);
    EXPECT_TRUE(frame.Views().empty());
}

TEST(LinkedViewFrame, DroppingLogsOnceWhenItStartsAndOnceWhenItStops)
{
    LinkedViewFrame frame;
    const auto runFrame = [&](std::uint32_t overCap, bool targetFails) {
        frame.BeginFrame();
        frame.NoteRequests({ .Requested = 1 + overCap, .OverCap = overCap });
        frame.AddView(RequestFor(1), 1, kMainRenderView, PixelRect{})->Outcome =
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
    frame.NoteRequests({ .Requested = 5, .OverCap = 2 });
    frame.AddView(RequestFor(1), 1, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    frame.AddView(RequestFor(2), 2, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoScratch;
    frame.AddView(RequestFor(3), 3, kMainRenderView, PixelRect{});
    EXPECT_EQ(frame.RequestCount(), 5u);
    EXPECT_EQ(frame.DrawnCount(), 1u);
    EXPECT_EQ(frame.DroppedCount(), 4u);
}

TEST(LinkedViewFrame, TheDropReportNamesEachCause)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    frame.NoteRequests({ .Requested = 6, .OverCap = 2 });
    frame.AddView(RequestFor(1), 1, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    frame.AddView(RequestFor(2), 2, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoTarget;
    frame.AddView(RequestFor(3), 3, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoScratch;
    frame.AddView(RequestFor(4), 4, kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoScratch;
    frame.AddView(RequestFor(5), 5, 3, PixelRect{})->Outcome = LinkedViewOutcome::ParentNotDrawn;
    const LinkedViewDropReport report = frame.FinishRecording();
    EXPECT_EQ(report.Dropped, 6u);
    EXPECT_EQ(report.OverCap, 2u);
    EXPECT_EQ(report.NoTarget, 1u);
    EXPECT_EQ(report.NoScratch, 2u);
    EXPECT_EQ(report.ParentNotDrawn, 1u);
}

TEST(LinkedViewFrame, AViewsSurfaceIsDrawnOnlyInTheViewItIsSeenIn)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    LinkedView* first = frame.AddView(RequestFor(1), 1, kMainRenderView, PixelRect{});
    LinkedView* inside = frame.AddView(RequestFor(2), 2, 1, PixelRect{});
    LinkedView* missing = frame.AddView(RequestFor(3), 3, 1, PixelRect{});
    LinkedView* beside = frame.AddView(RequestFor(4), 4, kMainRenderView, PixelRect{});
    first->Outcome = LinkedViewOutcome::Drawn;
    first->TargetBindless = 7;
    inside->Outcome = LinkedViewOutcome::Drawn;
    inside->TargetBindless = 9;
    missing->Outcome = LinkedViewOutcome::NoTarget;
    beside->Outcome = LinkedViewOutcome::NoScratch;
    EXPECT_EQ(frame.ParentSlotOf(0), kNoLinkedViewSlot);
    EXPECT_EQ(frame.ParentSlotOf(1), 0u);
    EXPECT_EQ(frame.ParentSlotOf(2), 0u);

    std::array<RenderViewFrame, 3> records;
    records[1].FlatApertures.push_back(Aperture(Vec3d{ 5.0f, 1.5f, 0.0f }, 180.0f));
    std::vector<LinkedViewSurfaceInstance> surfaces;

    EXPECT_EQ(frame.AppendSurfacesIn(kMainRenderView, records[0], surfaces), 1u);
    ASSERT_EQ(surfaces.size(), 2u) << "the two views seen in the main view, and nothing deeper";
    EXPECT_EQ(surfaces[0].Target, 7u);
    EXPECT_EQ(surfaces[1].Target, kNoLinkedViewTarget) << "a view that did not draw shows the flat colour";
    EXPECT_EQ(frame.SurfaceCountIn(kMainRenderView, records[0]), surfaces.size());

    surfaces.clear();
    EXPECT_EQ(frame.AppendSurfacesIn(1, records[1], surfaces), 1u);
    ASSERT_EQ(surfaces.size(), 3u) << "its two views and its flat aperture";
    EXPECT_EQ(surfaces[0].Target, 9u);
    EXPECT_EQ(surfaces[1].Target, kNoLinkedViewTarget);
    EXPECT_EQ(surfaces[2].Target, kNoLinkedViewTarget);
    EXPECT_EQ(frame.SurfaceCountIn(1, records[1]), surfaces.size());

    surfaces.clear();
    EXPECT_EQ(frame.AppendSurfacesIn(2, records[2], surfaces), 0u);
    EXPECT_TRUE(surfaces.empty());

    // Drawn without its optional work, the first view sheds its flat apertures and the
    // views inside it are not drawn: no surface of theirs is left to take unreserved scratch.
    records[1].FlatApertures.clear();
    inside->Outcome = LinkedViewOutcome::ParentNotDrawn;
    missing->Outcome = LinkedViewOutcome::ParentNotDrawn;
    surfaces.clear();
    EXPECT_EQ(frame.AppendSurfacesIn(1, records[1], surfaces), 0u);
    EXPECT_TRUE(surfaces.empty());
}

TEST(LinkedViewFrame, ASteadyFrameAllocatesNothing)
{
    LinkedViewFrame frame;
    const auto fill = [&] {
        frame.BeginFrame();
        LinkedView* view = frame.AddView(RequestFor(1), 1, kMainRenderView, PixelRect{});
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

TEST(LinkedViewSurface, IsTheRectangleAndAFlatColour)
{
    const ApertureFrame frame = Aperture(Vec3d{ 2.0f, 1.5f, -3.0f }, 180.0f, Vec2d{ 1.0f, 2.0f });
    const CameraRenderData eye = Eye(Vec3d{ 2.0f, 1.6f, 1.0f }, 0.0f);
    LinkedViewSurfaceLook look;
    look.FallbackColor = Vec3d(1.0f, 0.5f, 0.0f);
    const LinkedViewSurfaceInstance flat = MakeLinkedViewSurface(frame, eye, look);
    EXPECT_EQ(flat.Target, kNoLinkedViewTarget);
    EXPECT_EQ(flat.Shape, LinkedViewSurfaceShape::Rectangle);
    EXPECT_FLOAT_EQ(flat.Origin[0], 2.0f);
    EXPECT_NEAR(flat.Right[0], -1.0f, 1.0e-5f);
    EXPECT_NEAR(flat.Up[1], 2.0f, 1.0e-5f);
    EXPECT_EQ(flat.Color, 0xFF0080FFu);
    EXPECT_EQ(flat.ScreenLine[0], 0.0f);
    EXPECT_EQ(flat.ScreenLine[1], 0.0f);
    EXPECT_LT(flat.ScreenLine[2], 0.0f);

    EXPECT_EQ(MakeLinkedViewSurface(frame, eye, look, 17).Target, 17u);
}

TEST(LinkedViewSurface, AnEyeInTheOpeningDrawsTheScreenBehindThePlane)
{
    const ApertureFrame frame = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f);
    const LinkedViewSurfaceLook look;
    // On the plane and within its tolerance either side, inside the rectangle.
    for (const float offset : { 0.0f, 0.5f * ApertureTolerance::PlaneSide, -0.5f * ApertureTolerance::PlaneSide })
    {
        const CameraRenderData eye = Eye(Vec3d{ 0.3f, 1.2f, offset }, 0.0f);
        const LinkedViewSurfaceInstance surface = MakeLinkedViewSurface(frame, eye, look);
        EXPECT_EQ(surface.Shape, LinkedViewSurfaceShape::ScreenBehindPlane) << offset;
        for (const float x : { -1.0f, 0.0f, 1.0f })
            for (const float y : { -1.0f, 0.0f, 1.0f })
                EXPECT_LT(surface.ScreenLine[0] * x + surface.ScreenLine[1] * y + surface.ScreenLine[2], 0.0f)
                    << offset << " at " << x << "," << y;
    }
}

TEST(LinkedViewSurface, AnOrthographicEyeInTheOpeningStaysTheRectangle)
{
    const ApertureFrame frame = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f);
    const LinkedViewSurfaceLook look;
    CameraRenderData eye = Eye(Vec3d{ 0.3f, 1.2f, 0.0f }, 0.0f);
    ASSERT_EQ(MakeLinkedViewSurface(frame, eye, look).Shape, LinkedViewSurfaceShape::ScreenBehindPlane);

    eye.Projection = MakeVulkanOrthographic(-2.0f, 2.0f, -1.0f, 1.0f, kNear, kFar);
    eye.ViewProjection = eye.Projection * eye.View;
    ASSERT_TRUE(EyeInApertureOpening(frame, eye.Position));
    const LinkedViewSurfaceInstance surface = MakeLinkedViewSurface(frame, eye, look);
    EXPECT_EQ(surface.Shape, LinkedViewSurfaceShape::Rectangle);
    EXPECT_FLOAT_EQ(surface.Origin[0], frame.Origin.X);
    EXPECT_LT(surface.ScreenLine[2], 0.0f);
}

TEST(LinkedViewSurface, AnEyeOutsideTheOpeningSeesTheRectangle)
{
    const ApertureFrame frame = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f);
    const LinkedViewSurfaceLook look;
    // Past the plane tolerance in front, and on the plane beside the rectangle.
    for (const Vec3d position : { Vec3d{ 0.0f, 1.5f, 2.0f * ApertureTolerance::PlaneSide }, Vec3d{ 0.0f, 1.5f, 0.05f },
                                  Vec3d{ 1.5f, 1.5f, 0.0f } })
        EXPECT_EQ(MakeLinkedViewSurface(frame, Eye(position, 0.0f), look).Shape, LinkedViewSurfaceShape::Rectangle)
            << position.X << "," << position.Z;
}
