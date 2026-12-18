#include "LinkedViewTestScene.h"

#include "AllocationCounter.h"

#include <render/LinkedViewFrame.h>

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
} // namespace

TEST(LinkedViewFrame, PastTheViewSlotsAViewIsRefused)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    for (std::uint32_t view = 0; view < kMaxLinkedViews; ++view)
    {
        const LinkedView* added = frame.AddView(RequestFor(view + 1), kMainRenderView, PixelRect{});
        ASSERT_NE(added, nullptr);
        EXPECT_EQ(added->Record, kMainRenderView + 1 + view) << "each view takes the record after its slot";
    }
    EXPECT_EQ(frame.AddView(RequestFor(99), kMainRenderView, PixelRect{}), nullptr);
    EXPECT_EQ(frame.Views().size(), kMaxLinkedViews);
}

TEST(LinkedViewFrame, AViewIsSeenOnlyInAnEarlierRecord)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    EXPECT_EQ(frame.AddView(RequestFor(1), 1, PixelRect{}), nullptr) << "its own record";
    EXPECT_EQ(frame.AddView(RequestFor(1), 2, PixelRect{}), nullptr) << "a later record";
    ASSERT_NE(frame.AddView(RequestFor(1), kMainRenderView, PixelRect{}), nullptr);
    EXPECT_NE(frame.AddView(RequestFor(2), 1, PixelRect{}), nullptr);
    EXPECT_EQ(frame.Views().size(), 2u);
}

TEST(LinkedViewFrame, OnlyViewsThatDrewRankAsHeldNextFrame)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    frame.AddView(RequestFor(1), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    frame.AddView(RequestFor(2), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoTarget;
    frame.AddView(RequestFor(3, DockSide::B), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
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
        frame.AddView(RequestFor(1), kMainRenderView, PixelRect{})->Outcome =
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
    frame.AddView(RequestFor(1), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    frame.AddView(RequestFor(2), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoScratch;
    frame.AddView(RequestFor(3), kMainRenderView, PixelRect{});
    EXPECT_EQ(frame.RequestCount(), 5u);
    EXPECT_EQ(frame.DrawnCount(), 1u);
    EXPECT_EQ(frame.DroppedCount(), 4u);
}

TEST(LinkedViewFrame, TheDropReportNamesEachCause)
{
    LinkedViewFrame frame;
    frame.BeginFrame();
    frame.NoteRequests({ .Requested = 6, .OverCap = 2 });
    frame.AddView(RequestFor(1), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::Drawn;
    frame.AddView(RequestFor(2), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoTarget;
    frame.AddView(RequestFor(3), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoScratch;
    frame.AddView(RequestFor(4), kMainRenderView, PixelRect{})->Outcome = LinkedViewOutcome::NoScratch;
    frame.AddView(RequestFor(5), 3, PixelRect{})->Outcome = LinkedViewOutcome::ParentNotDrawn;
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
    LinkedView* first = frame.AddView(RequestFor(1), kMainRenderView, PixelRect{});
    LinkedView* inside = frame.AddView(RequestFor(2), 1, PixelRect{});
    LinkedView* missing = frame.AddView(RequestFor(3), 1, PixelRect{});
    LinkedView* beside = frame.AddView(RequestFor(4), kMainRenderView, PixelRect{});
    first->Outcome = LinkedViewOutcome::Drawn;
    first->TargetBindless = 7;
    inside->Outcome = LinkedViewOutcome::Drawn;
    inside->TargetBindless = 9;
    missing->Outcome = LinkedViewOutcome::NoTarget;
    beside->Outcome = LinkedViewOutcome::NoScratch;
    EXPECT_EQ(inside->Record, 2u);
    EXPECT_EQ(inside->Parent, first->Record);
    EXPECT_EQ(beside->Parent, kMainRenderView);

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
        LinkedView* view = frame.AddView(RequestFor(1), kMainRenderView, PixelRect{});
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
    EXPECT_NEAR(surface.Origin[0], frame.Origin.X, 1.0e-6f);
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

TEST(LinkedViewSurface, IsNeverDrawnPastTheEye)
{
    const ApertureFrame frame = Aperture(Vec3d{ 4000.0f, 1.5f, 0.0f }, 180.0f);
    const CameraRenderData eye = Eye(Vec3d{ 4000.0f, 1.5f, 2.0f * ApertureTolerance::PlaneSide }, 0.0f);
    const LinkedViewSurfaceInstance surface = MakeLinkedViewSurface(frame, eye, {});
    ASSERT_EQ(surface.Shape, LinkedViewSurfaceShape::Rectangle);
    EXPECT_GT(surface.Origin[2], 0.0f);
    EXPECT_LT(surface.Origin[2], eye.Position.Z);
}
