#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <render/LightComponentTypes.h>
#include <render/LightGpuTypes.h>
#include <render/LightPassage.h>
#include <render/PointLightComponent.h>
#include <render/RenderEntityKey.h>
#include <render/ShadowResidencyTypes.h>
#include <render/SpotLightComponent.h>

#include <cstdint>
#include <optional>

// The shadow view of a light carried through a link: one perspective from where the light is carried to, through
// the far aperture, so it holds everything the image can light. docs/renderer/linked-lights.md, "Shadows".

// The steepest light a shadowed image carries, in metres aside for each metre forward: about 83 degrees from the
// far aperture's normal. docs/renderer/linked-lights.md, "Limits".
inline constexpr float kSteepestShadowedImageSlope = 8.0f;

// The smallest tile's width in texels, less its guard: what a rim around an image's window is a share of.
inline constexpr float kSmallestShadowTileInnerTexels =
    static_cast<float>(kSpotShadowMinTileExtent - 2u * kSpotShadowGuardTexels);

// Images that draw with a shadow, a frame, unless render.light_images.max_shadowed says otherwise.
inline constexpr std::uint32_t kDefaultShadowedLightImages = 2;

// How a light that casts live shadows wants them drawn.
struct LightShadowSettings
{
    std::uint32_t TileSize = kSpotShadowTileExtent;
    ShadowUpdatePolicy Policy = ShadowUpdatePolicy::OnChange;
    float FilterTexels = kSpotShadowSoftnessMinTexels;
    float BiasScale = 1.0f;
};

// None when the light casts no live shadow.
[[nodiscard]] std::optional<LightShadowSettings> LightShadowSettingsOf(const PointLightComponent& light,
                                                                       float globalSoftness);
[[nodiscard]] std::optional<LightShadowSettings> LightShadowSettingsOf(const SpotLightComponent& light,
                                                                       float globalSoftness);

// The image without the light steeper than kSteepestShadowedImageSlope; none when all of it is.
[[nodiscard]] std::optional<GpuLightImage> WithoutSteepLight(const GpuLightImage& image);

// The window is wider than the aperture by the texels the filter and the receiver's offset reach past its edge.
[[nodiscard]] SpotShadowView MakeLightImageShadowView(const GpuLightImage& image, const LightShadowSettings& settings);

// Its LightIndex and Score are the choosing view's to fill in.
[[nodiscard]] SpotShadowRequest MakeLightImageShadowRequest(RenderEntityKey key, const GpuLightImage& image,
                                                            const LightPassage& passage,
                                                            const LightShadowSettings& settings);
