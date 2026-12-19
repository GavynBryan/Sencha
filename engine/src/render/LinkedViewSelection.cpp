#include <render/LinkedViewSelection.h>

#include <core/console/CVarRead.h>
#include <core/hash/Fnv1a.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Plane.h>
#include <render/LinkedViewCamera.h>
#include <render/OpeningCut.h>
#include <render/RenderViewFrame.h>
#include <world/RuntimeWorld.h>

#include <algorithm>
#include <cmath>
#include <optional>

static_assert(kMaxLinkedViewDepth <= kMaxLinkedViews, "a chain deeper than the view budget is never drawn");

struct LinkedViewSelection::Inputs
{
    std::span<const ResolvedLink> Active;
    std::span<const WaitingLinkEnd> Waiting;
    Mat4 Projection;
    LinkedViewSettings Settings;
    std::span<const LinkedViewPath> Held;
};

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

// `reach` is where the eye's surfaces can be drawn, and `within` the part of the
// screen it draws.
[[nodiscard]] std::optional<SeenAperture> SeeAperture(const ApertureFrame& frame, const CameraRenderData& eye,
                                                      const Frustum& reach, const NdcBounds& within)
{
    if (ClassifyApertureSide(frame, eye.Position) != ApertureSide::Front)
        return std::nullopt;
    if (!reach.IntersectsAabb(RectangleBox(frame)))
        return std::nullopt;
    const NdcBounds screen = ClipBounds(ApertureScreenBounds(SurfaceOverCut(frame), eye.ViewProjection), within);
    const float area = ScreenAreaFraction(screen);
    if (!(area > 0.0f))
        return std::nullopt;
    return SeenAperture{ screen, area };
}

// The main eye's reach: an aperture it is about to step through is closer than the
// near plane and still seen, as the surface the near plane cuts. A carried eye's reach
// is its own frustum, whose near plane is the exit plane.
[[nodiscard]] Frustum InFrontOfTheEye(const CameraRenderData& eye)
{
    Frustum beyondEye = eye.ViewFrustum;
    const Vec3d forward = Vec3d(-eye.View[2][0], -eye.View[2][1], -eye.View[2][2]).Normalized();
    beyondEye.Planes[Frustum::Near] = Plane::FromNormalAndPoint(forward, eye.Position);
    return beyondEye;
}

constexpr NdcBounds kWholeScreen{ .Min = { -1.0f, -1.0f }, .Max = { 1.0f, 1.0f }, .WholeView = true };

[[nodiscard]] float RankedArea(const LinkedViewRequest& request)
{
    return request.HeldLastFrame ? request.Area * kHeldViewAreaMargin : request.Area;
}

[[nodiscard]] const ApertureFrame& FrameOf(const ResolvedLink& link, DockSide side)
{
    return side == DockSide::A ? link.FrameA : link.FrameB;
}

[[nodiscard]] ZoneId ZoneOf(const ResolvedLink& link, DockSide side)
{
    return side == DockSide::A ? link.ZoneA : link.ZoneB;
}
} // namespace

LinkedViewPath ExtendPath(LinkedViewPath seenFrom, const LinkedViewKey& key)
{
    std::uint64_t hash = kFnv1aOffsetBasis;
    HashFnv1aValue(hash, seenFrom.Value);
    HashFnv1aValue(hash, key.Link.Value);
    HashFnv1aByte(hash, static_cast<std::uint8_t>(key.Near));
    return LinkedViewPath{ hash };
}

LinkedViewSettings ReadLinkedViewSettings(const ConsoleRegistry* console)
{
    const LinkedViewSettings defaults;
    const auto read = [&](std::string_view name, double fallback, double low, double high) {
        const double value = ReadCVarDouble(console, name, fallback);
        return std::isnan(value) ? fallback : std::clamp(value, low, high);
    };
    const auto count = [&](std::string_view name, std::uint32_t fallback, std::uint32_t low, std::uint32_t high) {
        return static_cast<std::uint32_t>(std::round(read(name, fallback, low, high)));
    };
    return LinkedViewSettings{
        .MaxViews = count("render.linked_views.max", defaults.MaxViews, 0, kMaxLinkedViews),
        .MaxDepth = count("render.linked_views.max_depth", defaults.MaxDepth, 1, kMaxLinkedViewDepth),
        .MinArea = static_cast<float>(read("render.linked_views.min_area", defaults.MinArea, 0.0, 1.0)),
        .NestedMinArea =
            static_cast<float>(read("render.linked_views.nested_min_area", defaults.NestedMinArea, 0.0, 1.0)),
    };
}

bool RanksAhead(const LinkedViewRequest& a, const LinkedViewRequest& b)
{
    if (a.NearVolume != b.NearVolume)
        return a.NearVolume;
    const float areaA = RankedArea(a);
    const float areaB = RankedArea(b);
    if (areaA != areaB)
        return areaA > areaB;
    if (a.Depth != b.Depth)
        return a.Depth < b.Depth;
    if (a.Key.Link.Value != b.Key.Link.Value)
        return a.Key.Link.Value < b.Key.Link.Value;
    if (a.Key.Near != b.Key.Near)
        return a.Key.Near == DockSide::A;
    return a.Path.Value < b.Path.Value;
}

void LinkedViewSelection::Select(std::span<const ResolvedLink> active, std::span<const WaitingLinkEnd> waiting,
                                 const CameraRenderData& eye, const LinkedViewSettings& settings,
                                 std::span<const LinkedViewPath> heldLastFrame)
{
    All.clear();
    FlatSurfaces.clear();
    ChosenCount = 0;
    DepthLimited = 0;
    BelowArea = 0;
    if (active.empty() && waiting.empty())
        return;

    const Inputs inputs{
        .Active = active, .Waiting = waiting, .Projection = eye.Projection, .Settings = settings, .Held = heldLastFrame
    };
    SeeFromMainEye(inputs, eye);
    while (ChosenCount < settings.MaxViews && ChosenCount < All.size())
    {
        ChooseNext();
        SeeFromView(inputs, ChosenCount);
    }
    std::sort(All.begin() + static_cast<std::ptrdiff_t>(ChosenCount), All.end(), RanksAhead);
}

void LinkedViewSelection::SeeFromMainEye(const Inputs& inputs, const CameraRenderData& eye)
{
    const Frustum reach = InFrontOfTheEye(eye);
    for (const ResolvedLink& link : inputs.Active)
    {
        for (const DockSide near : { DockSide::A, DockSide::B })
        {
            const ResolvedLinkEnd nearEnd = EndOf(link, near);
            if (!nearEnd.Participation.Visible)
                continue;
            // On the plane inside the rectangle, the eye is stepping through and the
            // opening is all it sees. A carried eye never is: on its far end's plane it is behind it.
            const std::optional<SeenAperture> seen = EyeInApertureOpening(*nearEnd.Frame, eye.Position)
                ? SeenAperture{ kWholeScreen, 1.0f }
                : SeeAperture(*nearEnd.Frame, eye, reach, kWholeScreen);
            if (seen)
                Offer(inputs, link, near, kMainEye, eye, seen->Screen, seen->Area,
                      NearVolumeTouches(eye, *nearEnd.Frame));
        }
    }
    for (const WaitingLinkEnd& end : inputs.Waiting)
        if (end.Participation.Visible && SeeAperture(end.Frame, eye, reach, kWholeScreen))
            FlatSurfaces.push_back({ kMainEye, end.Frame });
}

void LinkedViewSelection::SeeFromView(const Inputs& inputs, std::size_t view)
{
    // Offer appends to All, so what is read of the view is copied first.
    const CameraRenderData eye = All[view - 1].Camera;
    const NdcBounds within = All[view - 1].Screen;
    const ZoneId zone = All[view - 1].FarZone;
    for (const ResolvedLink& link : inputs.Active)
    {
        for (const DockSide near : { DockSide::A, DockSide::B })
        {
            if (ZoneOf(link, near) != zone)
                continue;
            if (const std::optional<SeenAperture> seen = SeeAperture(FrameOf(link, near), eye, eye.ViewFrustum, within))
                Offer(inputs, link, near, view, eye, seen->Screen, seen->Area, false);
        }
    }
    for (const WaitingLinkEnd& end : inputs.Waiting)
        if (end.Zone == zone && SeeAperture(end.Frame, eye, eye.ViewFrustum, within))
            FlatSurfaces.push_back({ view, end.Frame });
}

void LinkedViewSelection::Offer(const Inputs& inputs, const ResolvedLink& link, DockSide near, std::size_t seenBy,
                                const CameraRenderData& eye, const NdcBounds& screen, float area, bool nearVolume)
{
    const ApertureFrame& frame = FrameOf(link, near);
    const std::uint32_t depth = seenBy == kMainEye ? 1u : All[seenBy - 1].Depth + 1u;
    if (!ShowsWayThrough(link, near))
    {
        FlatSurfaces.push_back({ seenBy, frame });
        return;
    }
    const float floor =
        depth == 1 ? inputs.Settings.MinArea : std::max(inputs.Settings.MinArea, inputs.Settings.NestedMinArea);
    if (area < floor || depth > inputs.Settings.MaxDepth)
    {
        FlatSurfaces.push_back({ seenBy, frame });
        ++(area < floor ? BelowArea : DepthLimited);
        return;
    }
    const LinkedViewKey key{ link.Id, near };
    const LinkedViewPath path = ExtendPath(seenBy == kMainEye ? LinkedViewPath{} : All[seenBy - 1].Path, key);
    const ApertureFrame& far = FrameOf(link, OtherSide(near));
    const Transform3f& mapping = MappingFrom(link, near);
    All.push_back(LinkedViewRequest{
        .Key = key,
        .Path = path,
        .SeenBy = seenBy,
        .Depth = depth,
        .Near = frame,
        .Far = far,
        .Mapping = mapping,
        .FarZone = ExitZone(link, near),
        .FarPartition = ExitPartition(link, near),
        .Screen = screen,
        .Area = area,
        .NearVolume = nearVolume,
        .HeldLastFrame = std::ranges::find(inputs.Held, path) != inputs.Held.end(),
        .Camera = CarryCameraThroughLink(eye, inputs.Projection, mapping, far),
    });
}

void LinkedViewSelection::ChooseNext()
{
    std::size_t best = ChosenCount;
    for (std::size_t candidate = ChosenCount + 1; candidate < All.size(); ++candidate)
        if (RanksAhead(All[candidate], All[best]))
            best = candidate;
    std::swap(All[ChosenCount], All[best]);
    ++ChosenCount;
}

void PartitionsSeenThrough(const LinkedViewRequest& request, StoragePartitionSet& out)
{
    out.Clear();
    out.Add(request.FarPartition);
    out.Add(PersistentStoragePartition);
}
