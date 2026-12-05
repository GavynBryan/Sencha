#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <graphics/RenderExtent.h>
#include <render/LinkedViewCamera.h>
#include <render/LinkedViewSelection.h>
#include <render/RenderViewFrame.h>
#include <render/ScreenBounds.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The frame's linked views as extraction chose them and the features drew them:
// the one object the offscreen views and the composite share.
// docs/renderer/linked-views.md.

inline constexpr std::uint32_t kNoLinkedViewTarget = UINT32_MAX;

enum class LinkedViewOutcome : std::uint8_t
{
    Planned,
    Drawn,
    // Its target could not be acquired.
    NoTarget,
    // The frame scratch could not carry it beside the main view.
    NoScratch,
};

struct LinkedView
{
    LinkedViewKey Key{};
    // Index of the view record it was extracted into.
    std::size_t Record = 0;
    ApertureFrame Near{};
    NdcBounds Screen{};
    // The pixels of its target it draws, around the aperture.
    PixelRect Scissor{};
    LinkedViewOutcome Outcome = LinkedViewOutcome::Planned;
    std::uint32_t TargetBindless = kNoLinkedViewTarget;
};

// How the surfaces drawn on an aperture look: how far the box reaches behind the
// plane, metres, and the linear colour of a surface with no view to show.
struct LinkedViewSurfaceLook
{
    static constexpr float kDefaultDepth = 0.25f;
    float Depth = kDefaultDepth;
    Vec3d FallbackColor = Vec3d(0.02f, 0.02f, 0.025f);
};

// One surface as the surface pass reads it, mirrored by the instance inputs of
// linked_view_surface.vert.glsl.
struct LinkedViewSurfaceInstance
{
    float Origin[3]{};
    std::uint32_t Target = kNoLinkedViewTarget;
    // The rectangle's half axes, and how far the box reaches behind the plane.
    float Right[3]{};
    // Linear RGBA, a byte each, for a surface with no target.
    std::uint32_t Color = 0;
    float Up[3]{};
    float Pad0 = 0.0f;
    float Back[3]{};
    float Pad1 = 0.0f;
};
static_assert(sizeof(LinkedViewSurfaceInstance) == 64);

[[nodiscard]] LinkedViewSurfaceInstance MakeLinkedViewSurface(const ApertureFrame& frame,
                                                              const LinkedViewSurfaceLook& look,
                                                              std::uint32_t target = kNoLinkedViewTarget);

// The frame scratch one view's forward draw takes: its view uniform block and its
// instance stream.
struct LinkedViewScratchNeed
{
    std::uint64_t ViewUniformBytes = 0;
    std::uint64_t InstanceBytes = 0;
};

// Whether a linked view may draw: what it takes and what the main view will take
// after it must both fit what the pools can grant now. A linked view records
// before the main view, so this is what keeps the main view's block.
[[nodiscard]] bool AdmitLinkedViewScratch(std::uint64_t uniformAvailable, std::uint64_t instanceAvailable,
                                          const LinkedViewScratchNeed& view, const LinkedViewScratchNeed& main);

// Whether views were dropped this frame, and the start and end of a run of frames
// that dropped some: one log line each.
struct LinkedViewDropReport
{
    std::uint32_t Dropped = 0;
    bool Started = false;
    std::optional<RepeatedFailureLog::Episode> Ended;
};

class LinkedViewFrame
{
public:
    // Empties the frame's views and surfaces; keeps storage and last frame's held views.
    void BeginFrame();

    // Nullptr past kMaxLinkedViews.
    LinkedView* AddView(const LinkedViewRequest& request, std::size_t record, const PixelRect& scissor);
    [[nodiscard]] std::span<LinkedView> Views() { return std::span<LinkedView>(Slots).first(ViewCount); }
    [[nodiscard]] std::span<const LinkedView> Views() const
    {
        return std::span<const LinkedView>(Slots).first(ViewCount);
    }

    // Apertures the main view draws flat, and those each linked view meets.
    [[nodiscard]] std::vector<ApertureFrame>& MainFlat() { return MainFlatSurfaces; }
    [[nodiscard]] const std::vector<ApertureFrame>& MainFlat() const { return MainFlatSurfaces; }
    [[nodiscard]] std::vector<ApertureFrame>& FlatIn(std::size_t view) { return ViewFlatSurfaces[view]; }
    [[nodiscard]] const std::vector<ApertureFrame>& FlatIn(std::size_t view) const { return ViewFlatSurfaces[view]; }

    void NoteRequests(std::uint32_t requested, std::uint32_t overCap)
    {
        Requested = requested;
        OverCap = overCap;
    }
    [[nodiscard]] std::uint32_t RequestCount() const { return Requested; }
    [[nodiscard]] std::uint32_t OverCapCount() const { return OverCap; }
    [[nodiscard]] std::uint32_t DrawnCount() const;
    // Over the cap, or chosen and not drawn.
    [[nodiscard]] std::uint32_t DroppedCount() const;

    // After the views recorded: remembers which drew, for next frame's rank, and
    // closes the frame's drop period.
    [[nodiscard]] LinkedViewDropReport FinishRecording();
    [[nodiscard]] std::span<const LinkedViewKey> HeldLastFrame() const
    {
        return std::span<const LinkedViewKey>(Held).first(HeldCount);
    }

    // Every view target's extent this frame: the main target's, scaled.
    void SetTargetExtent(RenderExtent extent) { Extent = extent; }
    [[nodiscard]] RenderExtent TargetExtent() const { return Extent; }

    LinkedViewSurfaceLook Look;

private:
    RenderExtent Extent{};
    std::array<LinkedView, kMaxLinkedViews> Slots{};
    std::size_t ViewCount = 0;
    std::vector<ApertureFrame> MainFlatSurfaces;
    std::array<std::vector<ApertureFrame>, kMaxLinkedViews> ViewFlatSurfaces;
    std::array<LinkedViewKey, kMaxLinkedViews> Held{};
    std::size_t HeldCount = 0;
    std::uint32_t Requested = 0;
    std::uint32_t OverCap = 0;
    RepeatedFailureLog Drops;
};
