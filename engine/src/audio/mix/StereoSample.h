#pragma once

#include <cstdint>

struct StereoSample
{
    float Left = 0.0f;
    float Right = 0.0f;
};

[[nodiscard]] constexpr float SampleToFloat(std::int16_t sample)
{
    return static_cast<float>(sample) * (1.0f / 32768.0f);
}
