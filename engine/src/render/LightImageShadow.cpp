#include <render/LightImageShadow.h>

#include <core/hash/Fnv1a.h>
#include <render/CameraProjection.h>
#include <render/LightSelection.h>

#include <algorithm>
#include <cassert>
#include <cmath>

namespace
{
// The slopes, in metres aside for each metre forward, from Low to High, of the light that passes the aperture
// along one of its axes.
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
    const float lightPlaceInHalfExtents = axis.W;
    return SlopeRange{ (-lightPlaceInHalfExtents - 1.0f) * halfExtent / depth,
                       (-lightPlaceInHalfExtents + 1.0f) * halfExtent / depth };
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
[[nodiscard]] SlopeRange WidenedByFilterRim(const SlopeRange& slopes, float widestHalfSlope,
                                            const LightShadowSettings& settings)
{
    constexpr float kWidestRimTexels = kSmallestShadowTileInnerTexels / 8.0f;
    const float filterReachTexels = SpotShadowFilterReach(settings.FilterTexels);
    const float steepestSlope = std::max(std::abs(slopes.Low), std::abs(slopes.High));
    const float offsetTexels = filterReachTexels * settings.BiasScale;
    const float offsetSlopes =
        offsetTexels * 2.0f * widestHalfSlope / (kSmallestShadowTileInnerTexels - 2.0f * kWidestRimTexels);
    // Widening the window to hold the offset widens the texels that measure it: a series, summed with its ratio
    // held to a half.
    const float texelGrowthRatio = std::min(offsetSlopes, 0.5f);
    const float offsetOnThisAxisTexels = offsetTexels * std::hypot(1.0f, steepestSlope) * widestHalfSlope
                                       / slopes.HalfWidth() / (1.0f - texelGrowthRatio);
    const float rimTexels = std::min(filterReachTexels + offsetOnThisAxisTexels + 1.0f, kWidestRimTexels);
    const float halfSlope =
        slopes.HalfWidth() * kSmallestShadowTileInnerTexels / (kSmallestShadowTileInnerTexels - 2.0f * rimTexels);
    return SlopeRange{ slopes.Middle() - halfSlope, slopes.Middle() + halfSlope };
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
    const Vec3d light = image.Position();
    const Vec3d rows[3] = { Xyz(image.Across).Normalized(), Xyz(image.Up).Normalized(), -image.ApertureNormal() };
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

[[maybe_unused]] [[nodiscard]] bool HoldsNoSteepLight(const GpuLightImage& image)
{
    constexpr float kRoundingAllowance = 1.001f;
    for (const Vec4* axis : { &image.Across, &image.Up })
    {
        const SlopeRange slopes = SlopesAlong(*axis, image.DepthBehindAperture());
        if (std::abs(slopes.Low) > kSteepestShadowedImageSlope * kRoundingAllowance
            || std::abs(slopes.High) > kSteepestShadowedImageSlope * kRoundingAllowance)
            return false;
    }
    return true;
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
    const float depth = image.DepthBehindAperture();
    if (!DropSteepLight(kept.Across, depth) || !DropSteepLight(kept.Up, depth))
        return std::nullopt;
    return kept;
}

SpotShadowView MakeLightImageShadowView(const GpuLightImage& image, const LightShadowSettings& settings)
{
    assert(HoldsNoSteepLight(image));
    const float depth = image.DepthBehindAperture();
    const float range = image.Range();
    const SlopeRange openAcross = SlopesAlong(image.Across, depth);
    const SlopeRange openUp = SlopesAlong(image.Up, depth);
    const float widestHalf = std::max(openAcross.HalfWidth(), openUp.HalfWidth());
    const SlopeRange across = WidenedByFilterRim(openAcross, widestHalf, settings);
    const SlopeRange up = WidenedByFilterRim(openUp, widestHalf, settings);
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
                                              const LightPassage& passage, const LightShadowSettings& settings)
{
    const SpotShadowView view = MakeLightImageShadowView(image, settings);
    std::uint64_t state = HashSpotShadowState(view, settings.TileSize);
    HashLightPassage(state, passage);
    return SpotShadowRequest{
        .Key = key,
        .TileSize = settings.TileSize,
        .Policy = settings.Policy,
        .StateHash = state,
        .ViewProjection = view.ViewProjection,
        .SamplingParams = view.SamplingParams,
        .Bounds = Sphere(image.Position(), image.Range()),
        .CarriedThrough = passage,
    };
}
