#include <render/LightImageShadow.h>

#include <core/hash/Fnv1a.h>
#include <render/CameraProjection.h>
#include <render/LightSelection.h>

#include <algorithm>
#include <cmath>

namespace
{
// Metres aside for each metre forward, between which light passes the aperture along one of its axes.
struct SlopeRange
{
    float Low = 0.0f;
    float High = 0.0f;

    [[nodiscard]] float Middle() const { return 0.5f * (Low + High); }
    [[nodiscard]] float HalfWidth() const { return 0.5f * (High - Low); }
};

[[nodiscard]] Vec3d Xyz(const Vec4& vector)
{
    return Vec3d(vector.X, vector.Y, vector.Z);
}

// `axis` is GpuLightImage::Across or Up: a unit axis over the half extent, and the light's place in half extents.
[[nodiscard]] SlopeRange SlopesAlong(const Vec4& axis, float depth)
{
    const float halfExtent = 1.0f / Xyz(axis).Magnitude();
    return SlopeRange{ (-axis.W - 1.0f) * halfExtent / depth, (-axis.W + 1.0f) * halfExtent / depth };
}

[[nodiscard]] Vec4 AxisOfSlopes(const Vec3d& unitAxis, const SlopeRange& slopes, float depth)
{
    const Vec3d scaled = unitAxis / (slopes.HalfWidth() * depth);
    return Vec4(scaled.X, scaled.Y, scaled.Z, -slopes.Middle() / slopes.HalfWidth());
}

// False when no light along the axis is shallow enough.
[[nodiscard]] bool DropSteepLight(Vec4& axis, float depth)
{
    const SlopeRange all = SlopesAlong(axis, depth);
    const SlopeRange kept{ std::max(all.Low, -kSteepestShadowedImageSlope),
                           std::min(all.High, kSteepestShadowedImageSlope) };
    if (!(kept.Low < kept.High))
        return false;
    if (kept.Low != all.Low || kept.High != all.High)
        axis = AxisOfSlopes(Xyz(axis).Normalized(), kept, depth);
    return true;
}

// Wider by the rim, in texels of the smallest tile, that the filter and the receiver's offset reach past the
// edge. The offset is measured in texels of the widest axis, and what of it is towards the light's plane moves
// a surface on a steep ray aside too.
[[nodiscard]] SlopeRange WidenedForFilter(const SlopeRange& slopes, float widestHalf,
                                          const LightShadowSettings& settings)
{
    constexpr float kSmallestTile = static_cast<float>(kSpotShadowMinTileExtent - 2u * kSpotShadowGuardTexels);
    constexpr float kWidestRim = kSmallestTile / 8.0f;
    const float filter = SpotShadowFilterReach(settings.FilterTexels);
    const float steepest = std::max(std::abs(slopes.Low), std::abs(slopes.High));
    const float offsetTexels = filter * settings.BiasScale;
    const float offsetPerDepth = offsetTexels * 2.0f * widestHalf / (kSmallestTile - 2.0f * kWidestRim);
    const float offset = offsetTexels * std::hypot(1.0f, steepest) * widestHalf / slopes.HalfWidth()
                       / (1.0f - std::min(offsetPerDepth, 0.5f));
    const float rim = std::min(filter + offset + 1.0f, kWidestRim);
    const float half = slopes.HalfWidth() * kSmallestTile / (kSmallestTile - 2.0f * rim);
    return SlopeRange{ slopes.Middle() - half, slopes.Middle() + half };
}

// Near enough to take in casters between the light and the near aperture, which stand within `depth` of the light.
[[nodiscard]] float NearPlaneOf(float depth, float range)
{
    constexpr float kShareOfTheWayToTheAperture = 0.1f;
    constexpr float kNearestMetres = 0.02f;
    return std::clamp(depth * kShareOfTheWayToTheAperture, kNearestMetres, LightShadowNearPlane(range));
}

[[nodiscard]] Mat4 ViewAlongNormal(const GpuLightImage& image)
{
    const Vec3d light = Xyz(image.Light.PositionRange);
    const Vec3d rows[3] = { Xyz(image.Across).Normalized(), Xyz(image.Up).Normalized(), -Xyz(image.NormalDepth) };
    Mat4 view = Mat4::Identity();
    for (int row = 0; row < 3; ++row)
    {
        view[row][0] = rows[row].X;
        view[row][1] = rows[row].Y;
        view[row][2] = rows[row].Z;
        view[row][3] = -rows[row].Dot(light);
    }
    return view;
}

template <typename Light>
[[nodiscard]] std::optional<LightShadowSettings> SettingsOf(const Light& light, std::uint32_t tileSize,
                                                            float globalSoftness)
{
    if (!CastsLiveShadows(light))
        return std::nullopt;
    return LightShadowSettings{ .TileSize = tileSize,
                                .Policy = light.ShadowUpdate,
                                .FilterTexels = ShadowFilterTexels(light.ShadowSoftness, globalSoftness),
                                .BiasScale = std::max(light.ShadowBiasScale, 0.0f) };
}
} // namespace

std::optional<LightShadowSettings> LightShadowSettingsOf(const PointLightComponent& light, float globalSoftness)
{
    return SettingsOf(light, kSpotShadowTileExtent, globalSoftness);
}

std::optional<LightShadowSettings> LightShadowSettingsOf(const SpotLightComponent& light, float globalSoftness)
{
    return SettingsOf(light, static_cast<std::uint32_t>(light.ShadowResolution), globalSoftness);
}

std::optional<GpuLightImage> WithoutSteepLight(const GpuLightImage& image)
{
    GpuLightImage kept = image;
    if (!DropSteepLight(kept.Across, image.NormalDepth.W) || !DropSteepLight(kept.Up, image.NormalDepth.W))
        return std::nullopt;
    return kept;
}

SpotShadowView MakeLightImageShadowView(const GpuLightImage& image, const LightShadowSettings& settings)
{
    const float depth = image.NormalDepth.W;
    const float range = image.Light.PositionRange.W;
    const SlopeRange openAcross = SlopesAlong(image.Across, depth);
    const SlopeRange openUp = SlopesAlong(image.Up, depth);
    const float widestHalf = std::max(openAcross.HalfWidth(), openUp.HalfWidth());
    const SlopeRange across = WidenedForFilter(openAcross, widestHalf, settings);
    const SlopeRange up = WidenedForFilter(openUp, widestHalf, settings);
    const float widest = 2.0f * std::max(across.HalfWidth(), up.HalfWidth());

    SpotShadowView view;
    view.ViewProjection = MakeVulkanOffCentrePerspective(across.Low, across.High, up.Low, up.High,
                                                         NearPlaneOf(depth, range), range)
                        * ViewAlongNormal(image);
    view.SamplingParams = Vec4(range * widest / static_cast<float>(kSpotShadowInnerExtent), settings.FilterTexels,
                               settings.BiasScale, 0.0f);
    return view;
}

SpotShadowRequest MakeLightImageShadowRequest(RenderEntityKey key, const GpuLightImage& image,
                                              const LightImageRooms& rooms, const LightShadowSettings& settings)
{
    const SpotShadowView view = MakeLightImageShadowView(image, settings);
    std::uint64_t state = HashSpotShadowState(view, settings.TileSize);
    HashFnv1aValue(state, rooms.Mapping.Position);
    HashFnv1aValue(state, rooms.Mapping.Rotation);
    HashFnv1aValue(state, rooms.FrontOfNear);
    HashFnv1aValue(state, rooms.FrontOfFar);
    return SpotShadowRequest{
        .Key = key,
        .TileSize = settings.TileSize,
        .Policy = settings.Policy,
        .StateHash = state,
        .ViewProjection = view.ViewProjection,
        .SamplingParams = view.SamplingParams,
        .Bounds = Sphere(Xyz(image.Light.PositionRange), image.Light.PositionRange.W),
        .CarriedThrough = rooms,
    };
}
