#pragma once

#include <ecs/StoragePartitionSet.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/ApertureOcclusion.h>
#include <render/ScreenBounds.h>
#include <render/extract/Camera.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionIds.h>

#include <compare>
#include <cstdint>
#include <span>
#include <vector>

// Which links the frame draws a view through, and which apertures it draws flat.
// docs/renderer/linked-views.md, "Choosing views".

// A link seen through one of its ends: the end the eye looks into.
struct LinkedViewKey
{
    LinkId Link{};
    DockSide Near = DockSide::A;

    friend bool operator==(const LinkedViewKey&, const LinkedViewKey&) = default;
};

struct LinkedViewSettings
{
    // render.linked_views.max, clamped to kMaxLinkedViews by the reader.
    std::uint32_t MaxViews = 2;
    // render.linked_views.min_area: the share of the screen below which an
    // aperture asks for no view and is drawn flat.
    float MinArea = 0.0f;
};

// One aperture the eye looks into whose far side could be drawn.
struct LinkedViewRequest
{
    LinkedViewKey Key{};
    ApertureFrame Near{};
    ApertureFrame Far{};
    // Carries the near aperture's front to the far aperture's front.
    Transform3f Mapping{};
    ZoneId FarZone{};
    StoragePartitionId FarPartition{};
    NdcBounds Screen{};
    float Area = 0.0f;
    bool NearVolume = false;
    bool HeldLastFrame = false;
    // Proven unseen by the main view; only judged when the requests exceed the cap.
    bool Hidden = false;
};

// How much larger on screen a request must be to displace one that drew last
// frame, so two similar apertures at the cap do not trade the view each frame.
inline constexpr float kHeldViewAreaMargin = 1.25f;

// Whether `a` ranks ahead of `b`: one not proven hidden first, then the eye's near
// volume reaching the aperture, then projected area (a held request's counting
// kHeldViewAreaMargin times), then link id, side A first.
[[nodiscard]] bool RanksAhead(const LinkedViewRequest& a, const LinkedViewRequest& b);

// The frame's requests in rank order and the apertures drawn flat: a link end
// whose far side is not ready, not visible, not allowed this way, or too small.
// Visibility is each zone's participation. With `occlusion.Physics` and more
// requests than the cap, each is judged hidden or not from the main view.
// Retains storage; no links, no allocation.
class LinkedViewSelection
{
public:
    void Select(std::span<const ResolvedLink> active, std::span<const WaitingLinkEnd> waiting,
                const CameraRenderData& eye, const LinkedViewSettings& settings,
                std::span<const LinkedViewKey> heldLastFrame, const ApertureOcclusionInputs& occlusion = {});

    // Every request, in rank order.
    [[nodiscard]] std::span<const LinkedViewRequest> Requests() const { return Ranked; }
    // The requests that get a view: the first MaxViews of Requests().
    [[nodiscard]] std::span<const LinkedViewRequest> Chosen() const
    {
        return std::span<const LinkedViewRequest>(Ranked).first(ChosenCount);
    }
    // The requests past the cap; each is drawn flat, and counted as dropped unless hidden.
    [[nodiscard]] std::span<const LinkedViewRequest> OverCap() const
    {
        return std::span<const LinkedViewRequest>(Ranked).subspan(ChosenCount);
    }
    // Apertures in front of the eye that asked for no view.
    [[nodiscard]] std::span<const ApertureFrame> Flat() const { return FlatSurfaces; }

private:
    std::vector<LinkedViewRequest> Ranked;
    std::vector<ApertureFrame> FlatSurfaces;
    std::vector<Aabb3d> SeeThrough;
    std::size_t ChosenCount = 0;
};

// The apertures in `zone` a view drawn from `eye` meets, each drawn flat: no view
// is drawn from inside another.
void CollectAperturesSeenInView(std::span<const ResolvedLink> active, std::span<const WaitingLinkEnd> waiting,
                                const CameraRenderData& eye, ZoneId zone, std::vector<ApertureFrame>& out);

// The partitions a view through `request` extracts: its far zone's and the
// persistent partition. Never every resident zone.
void PartitionsSeenThrough(const LinkedViewRequest& request, StoragePartitionSet& out);
