#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredParameters.h>
#include <authored/AuthoredValueTraits.h>
#include <core/metadata/EnumSchema.h>
#include <math/Vec.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Golden input; expected output is GoldenDataType.sencha.h.expected.

enum class GoldenSky : std::uint8_t
{
    Clear,
    Rain,
};

template<>
struct EnumSchema<GoldenSky>
{
    static constexpr std::array Values = {
        EnumValue{ GoldenSky::Clear, "clear", "Clear" },
        EnumValue{ GoldenSky::Rain, "rain", "Rain" },
    };
};

struct SENCHA_RECORD GoldenTiming
{
    SENCHA_FIELD("attack")
    SENCHA_MIN(0)
    SENCHA_STEP(0.05)
    SENCHA_UNITS("s")
    SENCHA_OPTIONAL
    float Attack = 0.25f;

    SENCHA_FIELD("release")
    SENCHA_MIN(0)
    SENCHA_UNITS("s")
    SENCHA_OPTIONAL
    float Release = 0.5f;
};

struct SENCHA_RECORD GoldenRegion
{
    SENCHA_FIELD("key")
    SENCHA_STABLE_KEY
    std::string Key;

    SENCHA_FIELD("region")
    SENCHA_GAMEPLAY_TAG
    std::string Region;

    SENCHA_FIELD("scale")
    SENCHA_RANGE(0, 4)
    float Scale = 1.0f;
};

struct SENCHA_DATA_TYPE("test.codegen.golden_weather", 2)
       SENCHA_LABEL("Golden weather")
       SENCHA_DESCRIPTION("Weather a level can ask for.")
GoldenWeather
{
    SENCHA_FIELD("name")
    SENCHA_TOOLTIP("What players see.")
    std::string Name;

    SENCHA_FIELD("count")
    SENCHA_MIN(1)
    SENCHA_MAX(8)
    SENCHA_OPTIONAL
    int Count = 3;

    SENCHA_FIELD("backdrop")
    SENCHA_ASSET(Texture)
    std::string Backdrop;

    SENCHA_FIELD("next")
    SENCHA_DATA_ASSET("test.codegen.golden_weather")
    SENCHA_OPTIONAL
    std::string Next;

    SENCHA_FIELD("next_settings")
    SENCHA_PARAMETERS_OF("next")
    SENCHA_OPTIONAL
    std::vector<AuthoredParameterValue> NextSettings;

    SENCHA_FIELD("sky")
    SENCHA_OPTIONAL
    GoldenSky Sky = GoldenSky::Rain;

    SENCHA_FIELD("wind")
    SENCHA_WIDGET("direction")
    SENCHA_OPTIONAL
    Vec3d Wind{ 0.0f, 0.0f, 1.0f };

    SENCHA_FIELD("regions")
    SENCHA_WIDGET("cards")
    SENCHA_TITLED_BY("region")
    SENCHA_OPTIONAL
    std::vector<GoldenRegion> Regions;

    SENCHA_FIELD("gust")
    std::optional<GoldenTiming> Gust;

    SENCHA_INLINE
    GoldenTiming Timing;

    // Not authored: Finish derives it.
    float Span = 0.0f;

    static std::string Finish(GoldenWeather& weather)
    {
        if (weather.Name == "refused")
            return "the name 'refused' is refused";
        weather.Span = weather.Timing.Attack + weather.Timing.Release;
        return {};
    }
};
