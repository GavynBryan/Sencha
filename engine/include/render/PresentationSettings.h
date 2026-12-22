#pragma once

#include <authored/AuthoredAnnotations.h>
#include <core/json/JsonValue.h>
#include <math/Vec.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// How a view looks, resolved from the layers that author it: the game, a world,
// a graph and a scene. Docs: docs/renderer/presentation-settings.md.
inline constexpr std::string_view kPresentationSettingsType = "presentation.settings";
inline constexpr std::string_view kGamePresentationAsset = "asset://data/presentation.sdata";
inline constexpr std::uint32_t kPresentationSettingsVersion = 1;

struct BloomSettings
{
    bool Enabled = false;
    float Threshold = 1.0f;
    float Intensity = 1.0f;
    float Spread = 1.0f;

    friend bool operator==(const BloomSettings&, const BloomSettings&) = default;
};

// The air particles drift in: horizontal, with heading 0 blowing toward +Z
// and 90 toward +X.
struct WindSettings
{
    float Speed = 0.0f;
    float Heading = 0.0f;

    friend bool operator==(const WindSettings&, const WindSettings&) = default;
};

struct PresentationSettings
{
    BloomSettings Bloom;
    WindSettings Wind;

    friend bool operator==(const PresentationSettings&, const PresentationSettings&) = default;
};

struct SENCHA_RECORD BloomSettingsLayer
{
    SENCHA_FIELD("enabled") SENCHA_LABEL("Enabled") SENCHA_TOOLTIP("Whether the view blooms at all.")
    std::optional<bool> Enabled;

    SENCHA_FIELD("threshold") SENCHA_LABEL("Threshold") SENCHA_TOOLTIP("Light above this blooms.")
    SENCHA_MIN(0) SENCHA_STEP(0.05)
    std::optional<float> Threshold;

    SENCHA_FIELD("intensity") SENCHA_LABEL("Intensity") SENCHA_TOOLTIP("How strongly the glow is added back.")
    SENCHA_MIN(0) SENCHA_STEP(0.05)
    std::optional<float> Intensity;

    SENCHA_FIELD("spread") SENCHA_LABEL("Spread")
    SENCHA_TOOLTIP("Spacing of the blur's taps; past 1, thin lines show gaps.")
    SENCHA_MIN(0) SENCHA_STEP(0.05)
    std::optional<float> Spread;

    friend bool operator==(const BloomSettingsLayer&, const BloomSettingsLayer&) = default;
};

struct SENCHA_RECORD WindSettingsLayer
{
    SENCHA_FIELD("speed") SENCHA_LABEL("Speed")
    SENCHA_TOOLTIP("Metres a second; particles feel it as their emitter's wind setting says.")
    SENCHA_MIN(0) SENCHA_STEP(0.05)
    std::optional<float> Speed;

    SENCHA_FIELD("heading") SENCHA_LABEL("Heading") SENCHA_TOOLTIP("Degrees it blows toward: 0 is +Z, 90 is +X.")
    SENCHA_RANGE(0, 360) SENCHA_STEP(5)
    std::optional<float> Heading;

    friend bool operator==(const WindSettingsLayer&, const WindSettingsLayer&) = default;
};

// One layer's say: every field it leaves out is inherited from the layer below.
// The asset holds the game's layer; a world, graph and scene each hold one too.
struct SENCHA_DATA_TYPE("presentation.settings", 1)
       SENCHA_LABEL("Presentation settings")
       SENCHA_DESCRIPTION("How every view of the game looks, unless a world, graph or scene says otherwise.")
PresentationSettingsLayer
{
    SENCHA_FIELD("bloom") SENCHA_LABEL("Bloom") SENCHA_TOOLTIP("Light above the threshold spreads into a glow.")
    SENCHA_OPTIONAL
    BloomSettingsLayer Bloom;

    SENCHA_FIELD("wind") SENCHA_LABEL("Wind") SENCHA_TOOLTIP("The air particles drift in; only how they look.")
    SENCHA_OPTIONAL
    WindSettingsLayer Wind;

    [[nodiscard]] bool IsEmpty() const { return *this == PresentationSettingsLayer{}; }
    friend bool operator==(const PresentationSettingsLayer&, const PresentationSettingsLayer&) = default;
};

// A layer held outside an asset (a scene's or a world's) reads with
// ReadDataType(value, layer, error, nullptr, "$"). Writes only the fields the
// layer sets; an empty layer writes an empty object.
[[nodiscard]] JsonValue WritePresentationSettingsLayer(const PresentationSettingsLayer& layer);

// In world space, metres a second.
[[nodiscard]] Vec3d WindVelocity(const WindSettings& wind);

void ApplyPresentationSettingsLayer(PresentationSettings& settings, const PresentationSettingsLayer& layer);
// A layer that sets every field to the value `settings` resolved to.
[[nodiscard]] PresentationSettingsLayer AsPresentationLayer(const PresentationSettings& settings);


#if !defined(SENCHA_CODEGEN)
#  include <render/PresentationSettings.sencha.h>
#endif
