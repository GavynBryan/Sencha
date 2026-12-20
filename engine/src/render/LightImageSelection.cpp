#include <render/LightImageSelection.h>

#include <core/hash/Fnv1a.h>
#include <ecs/StoragePartitionSet.h>
#include <math/Angle.h>
#include <math/geometry/3d/ConeReach.h>
#include <math/geometry/3d/Sphere.h>
#include <render/LinkedViewCamera.h>
#include <render/ScreenBounds.h>
#include <render/extract/Camera.h>

#include <algorithm>
#include <cmath>

namespace
{
[[nodiscard]] Vec3d PositionOf(const GpuLight& light)
{
    return Vec3d(light.PositionRange.X, light.PositionRange.Y, light.PositionRange.Z);
}

[[nodiscard]] Vec3d DirectionOf(const GpuLight& light)
{
    return Vec3d(light.DirectionCone.X, light.DirectionCone.Y, light.DirectionCone.Z);
}

[[nodiscard]] bool IsSpot(const GpuLight& light)
{
    return (light.Type & kGpuLightTypeMask) == static_cast<std::uint32_t>(GpuLightType::Spot);
}

[[nodiscard]] bool LightReachesAperture(const GpuLight& light, const ApertureFrame& aperture)
{
    return SphereReachesApertureFromFront(aperture, PositionOf(light), light.PositionRange.W)
        && (!IsSpot(light)
            || ConeReachesSphere(PositionOf(light), DirectionOf(light), light.DirectionCone.W, aperture.Origin,
                                 aperture.HalfExtents.Magnitude()));
}

[[nodiscard]] GpuLight MapLightThroughWay(const GpuLight& light, const LightImageWay& way)
{
    GpuLight carried = light;
    const Vec3d position = way.Mapping.TransformPoint(PositionOf(light));
    const Vec3d direction = way.Mapping.Rotation.RotateVector(DirectionOf(light));
    carried.PositionRange = Vec4(position.X, position.Y, position.Z, light.PositionRange.W);
    carried.DirectionCone = Vec4(direction.X, direction.Y, direction.Z, light.DirectionCone.W);
    if (!way.Authored)
        carried.Type &= ~kGpuLightBakedBit;
    return carried;
}

[[nodiscard]] Aabb3d ClipToSphereBounds(const Aabb3d& a, const Sphere& sphere)
{
    const Vec3d reach(sphere.Radius, sphere.Radius, sphere.Radius);
    const Vec3d low = sphere.Center - reach;
    const Vec3d high = sphere.Center + reach;
    Aabb3d both;
    both.Min = Vec3d(std::max(a.Min.X, low.X), std::max(a.Min.Y, low.Y), std::max(a.Min.Z, low.Z));
    both.Max = Vec3d(std::min(a.Max.X, high.X), std::min(a.Max.Y, high.Y), std::min(a.Max.Z, high.Z));
    return both;
}

// The box of the pyramid from the light through the aperture, from the aperture to the
// light's range, within the light's own bounds.
[[nodiscard]] Aabb3d ReachOf(const GpuLightImage& image, const ApertureFrame& aperture)
{
    const Vec3d light = PositionOf(image.Light);
    const float range = image.Light.PositionRange.W;
    const float spread = std::max(range / image.NormalDepth.W, 1.0f);
    Aabb3d box = Aabb3d::Empty();
    for (const Vec3d& corner : CornersOf(aperture).Points)
    {
        box.ExpandToInclude(corner);
        box.ExpandToInclude(light + (corner - light) * spread);
    }
    box = ClipToSphereBounds(box, Sphere(light, range));
    if (IsSpot(image.Light))
        box = ClipToSphereBounds(
            box, MakeSpotBoundingSphere(light, DirectionOf(image.Light), range,
                                        ToDegrees(std::acos(std::clamp(image.Light.DirectionCone.W, -1.0f, 1.0f)))));
    return box;
}

void AskForShadow(const SpotShadowRequest& shadow, std::uint32_t imageIndex, float score,
                  std::vector<SpotShadowRequest>& requests)
{
    SpotShadowRequest& request = requests.emplace_back(shadow);
    request.LightIndex = imageIndex;
    request.Score = score;
}
} // namespace

bool LightImageKey::operator<(const LightImageKey& other) const
{
    if (Link.Value != other.Link.Value)
        return Link.Value < other.Link.Value;
    if (Source != other.Source)
        return Source == DockSide::A;
    if (Light != other.Light)
        return Light < other.Light;
    return Type < other.Type;
}

RenderEntityKey ShadowSlotKeyOf(const LightImageKey& image)
{
    std::uint64_t scope = kFnv1aOffsetBasis;
    HashFnv1aValue(scope, image.Link.Value);
    HashFnv1aValue(scope, image.Source);
    HashFnv1aValue(scope, image.Type);
    return RenderEntityKey{ .Scope = scope, .Entity = image.Light.Entity };
}

std::optional<LightImageCandidate> CarryLightThroughLink(RenderEntityKey key, const GpuLight& light,
                                                         const LightImageWay& way,
                                                         const std::optional<LightShadowSettings>& shadow)
{
    if (!LightReachesAperture(light, way.Near))
        return std::nullopt;
    std::optional<GpuLightImage> image = MakeGpuLightImage(MapLightThroughWay(light, way), way.Far);
    if (image && shadow)
        image = WithoutSteepLight(*image);
    if (!image)
        return std::nullopt;
    const Aabb3d reach = ReachOf(*image, way.Far);
    if (!reach.IsValid())
        return std::nullopt;
    LightImageCandidate candidate{
        .Key = { way.Link, way.Source, key, static_cast<GpuLightType>(light.Type & kGpuLightTypeMask) },
        .FarPartition = way.FarPartition,
        .Far = way.Far,
        .Image = *image,
        .Reach = reach,
    };
    if (shadow)
        candidate.Shadow = MakeLightImageShadowRequest(
            ShadowSlotKeyOf(candidate.Key), *image, MakeLightImageRooms(way.Near, way.Far, way.Mapping), *shadow);
    return candidate;
}

void LightImageSelection::Select(std::span<const LightImageCandidate> candidates,
                                 const StoragePartitionSet& partitions, const CameraRenderData& camera,
                                 LinkedViewPath view, std::uint32_t budget, RenderLightSet& lights,
                                 std::vector<SpotShadowRequest>* shadowRequests)
{
    lights.LightImageCount = 0;
    Ranking.clear();
    for (std::size_t index = 0; index < candidates.size(); ++index)
    {
        const LightImageCandidate& candidate = candidates[index];
        if (!partitions.Contains(candidate.FarPartition) || !camera.ViewFrustum.IntersectsAabb(candidate.Reach))
            continue;
        const GpuLight& light = candidate.Image.Light;
        Ranking.push_back(Ranked{
            .Candidate = index,
            .ApertureOnScreen = ScreenAreaFraction(ApertureScreenBounds(candidate.Far, camera.ViewProjection)) > 0.0f,
            .LitArea = ScreenAreaFraction(ProjectToNdc(candidate.Reach, camera.ViewProjection)),
            .Contribution = LightImportanceScore(PositionOf(light), light.PositionRange.W, light.ColorIntensity.W,
                                                 camera.Position),
            .HeldLastFrame = std::ranges::find(HeldLastFrame, Held{ view, candidate.Key }) != HeldLastFrame.end(),
        });
    }
    std::ranges::sort(Ranking, [&](const Ranked& a, const Ranked& b) {
        if (a.ApertureOnScreen != b.ApertureOnScreen)
            return a.ApertureOnScreen;
        if (a.LitArea != b.LitArea)
            return a.LitArea > b.LitArea;
        if (a.Contribution != b.Contribution)
            return a.Contribution > b.Contribution;
        if (a.HeldLastFrame != b.HeldLastFrame)
            return a.HeldLastFrame;
        return candidates[a.Candidate].Key < candidates[b.Candidate].Key;
    });

    const std::size_t packed = std::min<std::size_t>({ Ranking.size(), budget, kMaxLightImages });
    for (const Ranked& chosen : std::span<const Ranked>(Ranking).first(packed))
    {
        const LightImageCandidate& candidate = candidates[chosen.Candidate];
        if (shadowRequests != nullptr && candidate.Shadow)
            AskForShadow(*candidate.Shadow, lights.LightImageCount, chosen.Contribution, *shadowRequests);
        lights.LightImages[lights.LightImageCount++] = candidate.Image;
        HeldThisFrame.push_back(Held{ view, candidate.Key });
    }
    Counts.Candidates += static_cast<std::uint32_t>(Ranking.size());
    Counts.Packed += static_cast<std::uint32_t>(packed);
}

LightImageReport LightImageSelection::FinishFrame()
{
    HeldLastFrame.swap(HeldThisFrame);
    HeldThisFrame.clear();

    LightImageReport report;
    report.Counts = Counts;
    Counts = {};
    const RepeatedFailureLog::Report period = Drops.EndPeriod(report.Counts.Dropped());
    report.Started = period.Started;
    report.Ended = period.Ended;
    return report;
}
