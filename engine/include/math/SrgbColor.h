#pragma once

#include <math/Vec.h>

#include <cmath>
#include <cstdint>

// The sRGB transfer function, for one channel from 0 to 1.
[[nodiscard]] inline float SrgbToLinear(float srgb)
{
    return srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
}

[[nodiscard]] inline float LinearToSrgb(float linear)
{
    return linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
}

// `rgb` is an sRGB colour as 0xRRGGBB. The result is linear, with `alpha` as given.
[[nodiscard]] inline Vec4 SrgbHexToLinear(std::uint32_t rgb, float alpha = 1.0f)
{
    const auto channel = [rgb](int shift) {
        return SrgbToLinear(static_cast<float>((rgb >> shift) & 0xFF) / 255.0f);
    };
    return Vec4(channel(16), channel(8), channel(0), alpha);
}
