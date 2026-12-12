#include <render/LinkedViewFrame.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace
{
[[nodiscard]] std::uint32_t UnitByte(float value)
{
    const float clamped = std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
    return static_cast<std::uint32_t>(std::lround(clamped * 255.0f));
}

void Store(float (&out)[3], const Vec3d& value)
{
    out[0] = value.X;
    out[1] = value.Y;
    out[2] = value.Z;
}
} // namespace

LinkedViewSurfaceInstance MakeLinkedViewSurface(const ApertureFrame& frame, const CameraRenderData& eye,
                                                const LinkedViewSurfaceLook& look, std::uint32_t target)
{
    LinkedViewSurfaceInstance surface;
    Store(surface.Origin, frame.Origin);
    Store(surface.Right, frame.Right * frame.HalfExtents.X);
    Store(surface.Up, frame.Up * frame.HalfExtents.Y);
    surface.Target = target;
    surface.Color = UnitByte(look.FallbackColor.X) | (UnitByte(look.FallbackColor.Y) << 8)
                  | (UnitByte(look.FallbackColor.Z) << 16) | (255u << 24);
    const std::optional<Vec3d> behind = EyeInApertureOpening(frame, eye.Position)
                                          ? ScreenSideBehindAperture(eye.ViewProjection, frame)
                                          : std::nullopt;
    // An orthographic eye has no position in the opening to step through, and the rectangle
    // is exact for its parallel rays; docs/renderer/linked-views.md, "The surface".
    if (!behind)
        return surface;
    surface.Shape = LinkedViewSurfaceShape::ScreenBehindPlane;
    Store(surface.ScreenLine, *behind);
    return surface;
}

void AdmitLinkedViews(const ScratchRoom& room, const ScratchNeed& main, std::span<const LinkedViewScratchNeeds> views,
                      std::span<LinkedViewAdmission> out)
{
    ScratchNeed reserved = main;
    for (std::size_t view = 0; view < views.size() && view < out.size(); ++view)
    {
        const ScratchNeed essential = CombinedNeed(reserved, views[view].Essential);
        const ScratchNeed whole = CombinedNeed(essential, views[view].Optional);
        if (FitsScratch(room, whole))
        {
            out[view] = LinkedViewAdmission::Whole;
            reserved = whole;
        }
        else if (FitsScratch(room, essential))
        {
            out[view] = LinkedViewAdmission::WithoutOptional;
            reserved = essential;
        }
        else
            out[view] = LinkedViewAdmission::Dropped;
    }
}

void LinkedViewFrame::BeginFrame()
{
    ViewCount = 0;
    Requested = 0;
    OverCap = 0;
}

LinkedView* LinkedViewFrame::AddView(const LinkedViewRequest& request, std::size_t record, const PixelRect& scissor)
{
    if (ViewCount >= Slots.size())
        return nullptr;
    LinkedView& view = Slots[ViewCount++];
    view = LinkedView{
        .Key = request.Key, .Record = record, .Near = request.Near, .Screen = request.Screen, .Scissor = scissor };
    return &view;
}

std::uint32_t LinkedViewFrame::DrawnCount() const
{
    std::uint32_t drawn = 0;
    for (const LinkedView& view : Views())
        drawn += view.Outcome == LinkedViewOutcome::Drawn ? 1u : 0u;
    return drawn;
}

std::uint32_t LinkedViewFrame::DroppedCount() const
{
    return OverCap + static_cast<std::uint32_t>(ViewCount) - DrawnCount();
}

LinkedViewDropReport LinkedViewFrame::FinishRecording()
{
    HeldCount = 0;
    for (const LinkedView& view : Views())
        if (view.Outcome == LinkedViewOutcome::Drawn)
            Held[HeldCount++] = view.Key;

    LinkedViewDropReport report;
    report.Dropped = DroppedCount();
    report.OverCap = OverCap;
    for (const LinkedView& view : Views())
    {
        report.NoTarget += view.Outcome == LinkedViewOutcome::NoTarget ? 1u : 0u;
        report.NoScratch += view.Outcome == LinkedViewOutcome::NoScratch ? 1u : 0u;
    }
    for (std::uint32_t dropped = 0; dropped < report.Dropped; ++dropped)
        report.Started = Drops.Record() || report.Started;
    report.Ended = Drops.EndPeriod();
    return report;
}
