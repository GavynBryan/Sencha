#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <graphics/FrameScratchRing.h>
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

// The linear colour of a surface with no view to show.
struct LinkedViewSurfaceLook
{
    Vec3d FallbackColor = Vec3d(0.02f, 0.02f, 0.025f);
};

enum class LinkedViewSurfaceShape : std::uint32_t
{
    Rectangle,
    // The screen on the negative side of ScreenLine, for an eye in the opening
    // (EyeInApertureOpening), which sees the rectangle edge-on.
    ScreenBehindPlane,
};

// One surface as the surface pass reads it, mirrored by the instance inputs of
// linked_view_surface.vert.glsl.
struct LinkedViewSurfaceInstance
{
    float Origin[3]{};
    std::uint32_t Target = kNoLinkedViewTarget;
    // The rectangle's half axes.
    float Right[3]{};
    // Linear RGBA, a byte each, for a surface with no target.
    std::uint32_t Color = 0;
    float Up[3]{};
    LinkedViewSurfaceShape Shape = LinkedViewSurfaceShape::Rectangle;
    // Normalized device coordinates (a, b, c): a fragment is drawn where a x + b y + c < 0.
    float ScreenLine[3]{ 0.0f, 0.0f, -1.0f };
    float Pad = 0.0f;
};
static_assert(sizeof(LinkedViewSurfaceInstance) == 64);

[[nodiscard]] LinkedViewSurfaceInstance MakeLinkedViewSurface(const ApertureFrame& frame, const CameraRenderData& eye,
                                                              const LinkedViewSurfaceLook& look,
                                                              std::uint32_t target = kNoLinkedViewTarget);

// The frame scratch one view takes: what it cannot draw without (its view
// uniform block and instance stream) and what it can drop (particles, mesh
// particles, flat surfaces).
struct LinkedViewScratchNeeds
{
    ScratchNeed Essential{};
    ScratchNeed Optional{};
};

enum class LinkedViewAdmission : std::uint8_t
{
    Dropped,
    // Drawn without its particles and flat surfaces.
    WithoutOptional,
    Whole,
};

// Admits `views` in rank order. A linked view records before the main view, so
// each is admitted only beside everything the main view will take (`main`) and
// everything the views admitted before it take; its optional work goes first.
void AdmitLinkedViews(const ScratchRoom& room, const ScratchNeed& main, std::span<const LinkedViewScratchNeeds> views,
                      std::span<LinkedViewAdmission> out);

// Whether views were dropped this frame, and the start and end of a run of frames
// that dropped some: one log line each.
struct LinkedViewDropReport
{
    std::uint32_t Dropped = 0;
    // Dropped, by cause: past render.linked_views.max, no target, no frame scratch.
    std::uint32_t OverCap = 0;
    std::uint32_t NoTarget = 0;
    std::uint32_t NoScratch = 0;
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
    std::array<LinkedViewKey, kMaxLinkedViews> Held{};
    std::size_t HeldCount = 0;
    std::uint32_t Requested = 0;
    std::uint32_t OverCap = 0;
    RepeatedFailureLog Drops;
};
