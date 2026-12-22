#include <render/PresentationSettings.h>

#include <math/Angle.h>

#include <cmath>

static_assert(DataTypeDefinition<PresentationSettingsLayer>::TypeName == kPresentationSettingsType);
static_assert(DataTypeDefinition<PresentationSettingsLayer>::Version == kPresentationSettingsVersion);

namespace
{
void WriteFloat(JsonValue::Object& record, std::string_view key, const std::optional<float>& value)
{
    if (value)
        record.emplace_back(std::string(key), JsonValue(*value));
}

template <typename T>
void Inherit(T& resolved, const std::optional<T>& authored)
{
    if (authored)
        resolved = *authored;
}
} // namespace

JsonValue WritePresentationSettingsLayer(const PresentationSettingsLayer& layer)
{
    JsonValue::Object root;
    if (layer.Bloom != BloomSettingsLayer{})
    {
        JsonValue::Object bloom;
        if (layer.Bloom.Enabled)
            bloom.emplace_back("enabled", JsonValue(*layer.Bloom.Enabled));
        WriteFloat(bloom, "threshold", layer.Bloom.Threshold);
        WriteFloat(bloom, "intensity", layer.Bloom.Intensity);
        WriteFloat(bloom, "spread", layer.Bloom.Spread);
        root.emplace_back("bloom", JsonValue(std::move(bloom)));
    }
    if (layer.Wind != WindSettingsLayer{})
    {
        JsonValue::Object wind;
        WriteFloat(wind, "speed", layer.Wind.Speed);
        WriteFloat(wind, "heading", layer.Wind.Heading);
        root.emplace_back("wind", JsonValue(std::move(wind)));
    }
    return JsonValue(std::move(root));
}

void ApplyPresentationSettingsLayer(PresentationSettings& settings, const PresentationSettingsLayer& layer)
{
    Inherit(settings.Bloom.Enabled, layer.Bloom.Enabled);
    Inherit(settings.Bloom.Threshold, layer.Bloom.Threshold);
    Inherit(settings.Bloom.Intensity, layer.Bloom.Intensity);
    Inherit(settings.Bloom.Spread, layer.Bloom.Spread);
    Inherit(settings.Wind.Speed, layer.Wind.Speed);
    Inherit(settings.Wind.Heading, layer.Wind.Heading);
}

Vec3d WindVelocity(const WindSettings& wind)
{
    const float heading = ToRadians(wind.Heading);
    return Vec3d(std::sin(heading), 0.0f, std::cos(heading)) * wind.Speed;
}

PresentationSettingsLayer AsPresentationLayer(const PresentationSettings& settings)
{
    PresentationSettingsLayer layer;
    layer.Bloom = { .Enabled = settings.Bloom.Enabled,
                    .Threshold = settings.Bloom.Threshold,
                    .Intensity = settings.Bloom.Intensity,
                    .Spread = settings.Bloom.Spread };
    layer.Wind = { .Speed = settings.Wind.Speed, .Heading = settings.Wind.Heading };
    return layer;
}
