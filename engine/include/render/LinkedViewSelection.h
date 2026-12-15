#pragma once

#include <ecs/StoragePartitionSet.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/ScreenBounds.h>
#include <render/extract/Camera.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionIds.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class ConsoleRegistry;

// Which links the frame draws a view through, at every depth, and which apertures
// each eye draws flat. docs/renderer/linked-views.md, "Choosing views".

// A link seen through one of its ends: the end the eye looks into.
struct LinkedViewKey
{
    LinkId Link{};
    DockSide Near = DockSide::A;

    friend bool operator==(const LinkedViewKey&, const LinkedViewKey&) = default;
};

// The chain of link ends from the main eye to a view, folded into one value, so a
// view down a corridor of one repeated link is known again next frame.
struct LinkedViewPath
{
    std::uint64_t Value = 0;

    friend bool operator==(const LinkedViewPath&, const LinkedViewPath&) = default;
};

[[nodiscard]] LinkedViewPath ExtendPath(LinkedViewPath seenFrom, const LinkedViewKey& key);

// The deepest a chain of views can go: one view per link, so the view budget's own ceiling.
inline constexpr std::uint32_t kMaxLinkedViewDepth = 8;

struct LinkedViewSettings
{
    // render.linked_views.max: views drawn per frame at every depth together.
    std::uint32_t MaxViews = 4;
    // render.linked_views.max_depth: an aperture seen through this many links is drawn flat.
    std::uint32_t MaxDepth = 4;
    // render.linked_views.min_area: the share of the screen below which an
    // aperture asks for no view and is drawn flat.
    float MinArea = 0.0f;
    // render.linked_views.nested_min_area: the same for an aperture seen through a link.
    float NestedMinArea = 0.001f;
};

// The render.linked_views.* cvars, each clamped to its range; the defaults without a console.
[[nodiscard]] LinkedViewSettings ReadLinkedViewSettings(const ConsoleRegistry* console);

// Which eye sees a request or a flat aperture: the main eye, or the n-th chosen
// view, Chosen()[n - 1].
inline constexpr std::size_t kMainEye = 0;

// One aperture an eye looks into whose far side could be drawn.
struct LinkedViewRequest
{
    LinkedViewKey Key{};
    LinkedViewPath Path{};
    std::size_t SeenBy = kMainEye;
    // Links between the main eye and the far side: 1 for an aperture the main eye sees.
    std::uint32_t Depth = 1;
    ApertureFrame Near{};
    ApertureFrame Far{};
    // Carries the near aperture's front to the far aperture's front.
    Transform3f Mapping{};
    ZoneId FarZone{};
    StoragePartitionId FarPartition{};
    // Where the aperture lands on screen, clipped to the view it is seen in.
    NdcBounds Screen{};
    float Area = 0.0f;
    bool NearVolume = false;
    bool HeldLastFrame = false;
    // The eye that sees it, carried through it.
    CameraRenderData Camera{};
};

// An aperture an eye sees that shows no view.
struct LinkedViewFlatAperture
{
    std::size_t SeenBy = kMainEye;
    ApertureFrame Frame{};
};

// How much larger on screen a request must be to displace one that drew last
// frame, so two similar apertures at the cap do not trade the view each frame.
inline constexpr float kHeldViewAreaMargin = 1.25f;

// Whether `a` ranks ahead of `b`: the main eye's near volume reaching the aperture,
// then the clipped area (a held request's counting kHeldViewAreaMargin times), then
// fewer links deep, link id, side A first, and the path.
[[nodiscard]] bool RanksAhead(const LinkedViewRequest& a, const LinkedViewRequest& b);

// The frame's views, chosen best first from one budget; a view is never chosen before
// the view it is seen in. Retains storage; no links, no allocation.
class LinkedViewSelection
{
public:
    // `eye` is the main eye, its projection untilted; every view is carried from it.
    void Select(std::span<const ResolvedLink> active, std::span<const WaitingLinkEnd> waiting,
                const CameraRenderData& eye, const LinkedViewSettings& settings,
                std::span<const LinkedViewPath> heldLastFrame);

    // Every request: the chosen ones, then the ones past the cap.
    [[nodiscard]] std::span<const LinkedViewRequest> Requests() const { return All; }
    // The requests that get a view, in the order chosen.
    [[nodiscard]] std::span<const LinkedViewRequest> Chosen() const
    {
        return std::span<const LinkedViewRequest>(All).first(ChosenCount);
    }
    // The requests past the cap, in rank order; each is drawn flat and counted as dropped.
    [[nodiscard]] std::span<const LinkedViewRequest> OverCap() const
    {
        return std::span<const LinkedViewRequest>(All).subspan(ChosenCount);
    }
    // Apertures an eye sees that asked for no view.
    [[nodiscard]] std::span<const LinkedViewFlatAperture> Flat() const { return FlatSurfaces; }
    // Of those, the ones a view one link shallower would have asked for.
    [[nodiscard]] std::uint32_t DepthLimitedCount() const { return DepthLimited; }
    // Of those, the ones below render.linked_views.min_area or nested_min_area.
    [[nodiscard]] std::uint32_t BelowAreaCount() const { return BelowArea; }

private:
    struct Inputs;

    void SeeFromMainEye(const Inputs& inputs, const CameraRenderData& eye);
    void SeeFromView(const Inputs& inputs, std::size_t view);
    void Offer(const Inputs& inputs, const ResolvedLink& link, DockSide near, std::size_t seenBy,
               const CameraRenderData& eye, const NdcBounds& screen, float area, bool nearVolume);
    void ChooseNext();

    std::vector<LinkedViewRequest> All;
    std::vector<LinkedViewFlatAperture> FlatSurfaces;
    std::size_t ChosenCount = 0;
    std::uint32_t DepthLimited = 0;
    std::uint32_t BelowArea = 0;
};

// The partitions a view through `request` extracts: its far zone's and the
// persistent partition. Never every resident zone.
void PartitionsSeenThrough(const LinkedViewRequest& request, StoragePartitionSet& out);
