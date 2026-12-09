#include <render/LinkedViewSelection.h>

#include <render/LinkedViewCamera.h>

#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Plane.h>
#include <world/RuntimeWorld.h>

#include <algorithm>
#include <optional>

namespace
{
[[nodiscard]] Aabb3d RectangleBox(const ApertureFrame& frame)
{
    Aabb3d box = Aabb3d::Empty();
    for (const Vec3d& point : CornersOf(frame).Points)
        box.ExpandToInclude(point);
    return box;
}

// An aperture whose front the eye stands before and whose rectangle reaches the
// screen, with where it lands.
struct SeenAperture
{
    NdcBounds Screen{};
    float Area = 0.0f;
};

[[nodiscard]] std::optional<SeenAperture> SeeAperture(const ApertureFrame& frame, const CameraRenderData& eye)
{
    if (ClassifyApertureSide(frame, eye.Position) != ApertureSide::Front)
        return std::nullopt;
    // An aperture the eye is about to step through is closer than the near plane;
    // it is still seen, as the surface the near plane cuts.
    Frustum beyondEye = eye.ViewFrustum;
    const Vec3d forward = Vec3d(-eye.View[2][0], -eye.View[2][1], -eye.View[2][2]).Normalized();
    beyondEye.Planes[Frustum::Near] = Plane::FromNormalAndPoint(forward, eye.Position);
    if (!beyondEye.IntersectsAabb(RectangleBox(frame)))
        return std::nullopt;
    const NdcBounds screen = ApertureScreenBounds(frame, eye.ViewProjection);
    const float area = ScreenAreaFraction(screen);
    if (!(area > 0.0f))
        return std::nullopt;
    return SeenAperture{ screen, area };
}

// As the main eye sees it: on the plane inside the rectangle the eye is stepping
// through, and the opening is all it sees. A view's carried eye never is; on its
// far end's plane it is behind it.
[[nodiscard]] std::optional<SeenAperture> SeeApertureFromTheMainEye(const ApertureFrame& frame,
                                                                    const CameraRenderData& eye)
{
    if (ClassifyApertureSide(frame, eye.Position) == ApertureSide::On
        && InsideApertureRectangle(frame, ApertureCoordinates(frame, eye.Position), 0.0f))
        return SeenAperture{ NdcBounds{ .WholeView = true }, 1.0f };
    return SeeAperture(frame, eye);
}
} // namespace

bool LooksBackAtTheRig(const CameraRenderData& eye, const LinkedViewKey& key)
{
    return eye.CarriedThrough.IsValid() && key == LinkedViewKey{ eye.CarriedThrough, eye.CarriedOutOf };
}

bool RanksAhead(const LinkedViewRequest& a, const LinkedViewRequest& b)
{
    if (a.NearVolume != b.NearVolume)
        return a.NearVolume;
    const float areaA = a.HeldLastFrame ? a.Area * kHeldViewAreaMargin : a.Area;
    const float areaB = b.HeldLastFrame ? b.Area * kHeldViewAreaMargin : b.Area;
    if (areaA != areaB)
        return areaA > areaB;
    if (a.Key.Link.Value != b.Key.Link.Value)
        return a.Key.Link.Value < b.Key.Link.Value;
    return a.Key.Near == DockSide::A && b.Key.Near == DockSide::B;
}

void LinkedViewSelection::Select(std::span<const ResolvedLink> active, std::span<const WaitingLinkEnd> waiting,
                                 const CameraRenderData& eye, const LinkedViewSettings& settings,
                                 std::span<const LinkedViewKey> heldLastFrame)
{
    Ranked.clear();
    FlatSurfaces.clear();
    ChosenCount = 0;

    for (const ResolvedLink& link : active)
    {
        for (const DockSide near : { DockSide::A, DockSide::B })
        {
            const ResolvedLinkEnd nearEnd = EndOf(link, near);
            if (!nearEnd.Participation.Visible)
                continue;
            const std::optional<SeenAperture> seen = SeeApertureFromTheMainEye(*nearEnd.Frame, eye);
            if (!seen)
                continue;
            if (!ShowsWayThrough(link, near) || seen->Area < settings.MinArea)
            {
                FlatSurfaces.push_back(*nearEnd.Frame);
                continue;
            }
            const LinkedViewKey key{ link.Id, near };
            Ranked.push_back(LinkedViewRequest{
                .Key = key,
                .Near = *nearEnd.Frame,
                .Far = *EndOf(link, OtherSide(near)).Frame,
                .Mapping = MappingFrom(link, near),
                .FarZone = ExitZone(link, near),
                .FarPartition = ExitPartition(link, near),
                .Screen = seen->Screen,
                .Area = seen->Area,
                .NearVolume = NearVolumeTouches(eye, *nearEnd.Frame),
                .HeldLastFrame = std::ranges::find(heldLastFrame, key) != heldLastFrame.end(),
            });
        }
    }
    for (const WaitingLinkEnd& end : waiting)
        if (end.Participation.Visible && SeeAperture(end.Frame, eye))
            FlatSurfaces.push_back(end.Frame);

    std::ranges::sort(Ranked, RanksAhead);
    ChosenCount = std::min<std::size_t>(Ranked.size(), settings.MaxViews);
}

void CollectAperturesSeenInView(std::span<const ResolvedLink> active, std::span<const WaitingLinkEnd> waiting,
                                const CameraRenderData& eye, ZoneId zone, std::vector<ApertureFrame>& out)
{
    out.clear();
    for (const ResolvedLink& link : active)
    {
        if (link.ZoneA == zone && SeeAperture(link.FrameA, eye))
            out.push_back(link.FrameA);
        if (link.ZoneB == zone && SeeAperture(link.FrameB, eye))
            out.push_back(link.FrameB);
    }
    for (const WaitingLinkEnd& end : waiting)
        if (end.Zone == zone && SeeAperture(end.Frame, eye))
            out.push_back(end.Frame);
}

void PartitionsSeenThrough(const LinkedViewRequest& request, StoragePartitionSet& out)
{
    out.Clear();
    out.Add(request.FarPartition);
    out.Add(PersistentStoragePartition);
}
