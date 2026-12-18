#include <render/LinkedViewFrame.h>

#include <algorithm>
#include <cmath>
#include <limits>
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

// Metres in front of its wall: docs/renderer/linked-views.md, "The surface". Never past the eye.
[[nodiscard]] float PositionRoundingLift(const ApertureFrame& frame, const Vec3d& eye)
{
    // Six spacings at 200 m is 0.092 mm, a position's worst rounding out to 1.5 km from the eye.
    constexpr float kFloatSpacings = 6.0f;
    constexpr float kLeastReachMetres = 200.0f;
    const float fromOrigin = std::max({ std::abs(frame.Origin.X), std::abs(frame.Origin.Y), std::abs(frame.Origin.Z) })
                           + std::max(frame.HalfExtents.X, frame.HalfExtents.Y);
    const float reach = std::max(fromOrigin, kLeastReachMetres);
    const float floatSpacing = std::nextafter(reach, std::numeric_limits<float>::infinity()) - reach;
    const float eyeInFront = std::max(ApertureSignedDistance(frame, eye), 0.0f);
    return std::min(kFloatSpacings * floatSpacing, 0.5f * eyeInFront);
}
} // namespace

LinkedViewSurfaceInstance MakeLinkedViewSurface(const ApertureFrame& frame, const CameraRenderData& eye,
                                                const LinkedViewSurfaceLook& look, std::uint32_t target)
{
    LinkedViewSurfaceInstance surface;
    Store(surface.Origin, frame.Origin + frame.Normal * PositionRoundingLift(frame, eye.Position));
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

void LinkedViewFrame::BeginFrame()
{
    ViewCount = 0;
    Counts = {};
}

LinkedView* LinkedViewFrame::AddView(const LinkedViewRequest& request, std::size_t parent, const PixelRect& scissor)
{
    const std::size_t record = kMainRenderView + 1 + ViewCount;
    if (ViewCount >= Slots.size() || parent >= record)
        return nullptr;
    LinkedView& view = Slots[ViewCount++];
    view = LinkedView{ .Key = request.Key,
                       .Path = request.Path,
                       .Record = record,
                       .Parent = parent,
                       .Near = request.Near,
                       .Screen = request.Screen,
                       .Scissor = scissor };
    return &view;
}

std::uint32_t LinkedViewFrame::AppendSurfacesIn(std::size_t record, const RenderViewFrame& view,
                                                std::vector<LinkedViewSurfaceInstance>& out) const
{
    std::uint32_t withImage = 0;
    for (const LinkedView& linked : Views())
    {
        // A view drawn without its optional work sheds the surfaces seen in it with its flat ones.
        if (linked.Parent != record || linked.Outcome == LinkedViewOutcome::ParentNotDrawn)
            continue;
        const bool drawn = linked.Outcome == LinkedViewOutcome::Drawn;
        out.push_back(MakeLinkedViewSurface(linked.Near, view.Camera, Look,
                                            drawn ? linked.TargetBindless : kNoLinkedViewTarget));
        withImage += drawn ? 1u : 0u;
    }
    for (const ApertureFrame& flat : view.FlatApertures)
        out.push_back(MakeLinkedViewSurface(flat, view.Camera, Look));
    return withImage;
}

std::size_t LinkedViewFrame::SurfaceCountIn(std::size_t record, const RenderViewFrame& view) const
{
    std::size_t surfaces = view.FlatApertures.size();
    for (const LinkedView& linked : Views())
        surfaces += linked.Parent == record ? 1u : 0u;
    return surfaces;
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
    return Counts.OverCap + static_cast<std::uint32_t>(ViewCount) - DrawnCount();
}

LinkedViewDropReport LinkedViewFrame::FinishRecording()
{
    HeldCount = 0;
    for (const LinkedView& view : Views())
        if (view.Outcome == LinkedViewOutcome::Drawn)
            Held[HeldCount++] = view.Path;

    LinkedViewDropReport report;
    report.Dropped = DroppedCount();
    report.OverCap = Counts.OverCap;
    for (const LinkedView& view : Views())
    {
        report.NoTarget += view.Outcome == LinkedViewOutcome::NoTarget ? 1u : 0u;
        report.NoScratch += view.Outcome == LinkedViewOutcome::NoScratch ? 1u : 0u;
        report.ParentNotDrawn += view.Outcome == LinkedViewOutcome::ParentNotDrawn ? 1u : 0u;
    }
    for (std::uint32_t dropped = 0; dropped < report.Dropped; ++dropped)
        report.Started = Drops.Record() || report.Started;
    report.Ended = Drops.EndPeriod();
    return report;
}
