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
    // The view it is seen in was not drawn, or drew without its surfaces.
    ParentNotDrawn,
};

inline constexpr std::size_t kNoLinkedViewSlot = SIZE_MAX;

struct LinkedView
{
    LinkedViewKey Key{};
    LinkedViewPath Path{};
    // Index of the view record it was extracted into, and of the one its surface is drawn in.
    std::size_t Record = 0;
    std::size_t Parent = kMainRenderView;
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

// Admits `views` in the order chosen, each beside `main` and the views before it, its
// optional work shed first. A view whose parent slot (kNoLinkedViewSlot: the main view)
// was not admitted whole is dropped without reserving. docs/renderer/linked-views.md, "Limits".
void AdmitLinkedViews(const ScratchRoom& room, const ScratchNeed& main, std::span<const LinkedViewScratchNeeds> views,
                      std::span<const std::size_t> parents, std::span<LinkedViewAdmission> out);

// Whether views were dropped this frame, and the start and end of a run of frames
// that dropped some: one log line each.
struct LinkedViewDropReport
{
    std::uint32_t Dropped = 0;
    // Dropped, by cause: past render.linked_views.max, no target, no frame scratch.
    std::uint32_t OverCap = 0;
    std::uint32_t NoTarget = 0;
    std::uint32_t NoScratch = 0;
    std::uint32_t ParentNotDrawn = 0;
    bool Started = false;
    std::optional<RepeatedFailureLog::Episode> Ended;
};

// What selection made of the frame's requests.
struct LinkedViewRequestCounts
{
    // Chosen and past the cap.
    std::uint32_t Requested = 0;
    std::uint32_t OverCap = 0;
    // Apertures drawn flat for lying deeper than render.linked_views.max_depth, or
    // covering less than its area floor: not drops.
    std::uint32_t DepthLimited = 0;
    std::uint32_t BelowArea = 0;
};

class LinkedViewFrame
{
public:
    // Empties the frame's views and surfaces; keeps storage and last frame's held views.
    void BeginFrame();

    // Nullptr past kMaxLinkedViews.
    LinkedView* AddView(const LinkedViewRequest& request, std::size_t record, std::size_t parent,
                        const PixelRect& scissor);
    [[nodiscard]] std::span<LinkedView> Views() { return std::span<LinkedView>(Slots).first(ViewCount); }
    [[nodiscard]] std::span<const LinkedView> Views() const
    {
        return std::span<const LinkedView>(Slots).first(ViewCount);
    }
    // The slot of the view `Views()[slot]` is seen in, or kNoLinkedViewSlot for the main view.
    [[nodiscard]] std::size_t ParentSlotOf(std::size_t slot) const;

    // The surfaces record `record` draws, seen from `view`'s camera: each view seen in
    // it, its image when it drew and the flat colour when not, then the apertures it
    // draws flat. Returns how many show an image.
    std::uint32_t AppendSurfacesIn(std::size_t record, const RenderViewFrame& view,
                                   std::vector<LinkedViewSurfaceInstance>& out) const;
    [[nodiscard]] std::size_t SurfaceCountIn(std::size_t record, const RenderViewFrame& view) const;

    void NoteRequests(const LinkedViewRequestCounts& counts) { Counts = counts; }
    [[nodiscard]] const LinkedViewRequestCounts& RequestCounts() const { return Counts; }
    [[nodiscard]] std::uint32_t RequestCount() const { return Counts.Requested; }
    [[nodiscard]] std::uint32_t OverCapCount() const { return Counts.OverCap; }
    [[nodiscard]] std::uint32_t DrawnCount() const;
    // Over the cap, or chosen and not drawn.
    [[nodiscard]] std::uint32_t DroppedCount() const;

    // After the views recorded: remembers which drew, for next frame's rank, and
    // closes the frame's drop period.
    [[nodiscard]] LinkedViewDropReport FinishRecording();
    [[nodiscard]] std::span<const LinkedViewPath> HeldLastFrame() const
    {
        return std::span<const LinkedViewPath>(Held).first(HeldCount);
    }

    // Every view target's extent this frame: the main target's, scaled.
    void SetTargetExtent(RenderExtent extent) { Extent = extent; }
    [[nodiscard]] RenderExtent TargetExtent() const { return Extent; }

    LinkedViewSurfaceLook Look;

private:
    RenderExtent Extent{};
    std::array<LinkedView, kMaxLinkedViews> Slots{};
    std::size_t ViewCount = 0;
    std::array<LinkedViewPath, kMaxLinkedViews> Held{};
    std::size_t HeldCount = 0;
    LinkedViewRequestCounts Counts;
    RepeatedFailureLog Drops;
};
