#include <math/Rgb9e5.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr int kMantissaBits = 9;
constexpr int kExpBias = 15;
constexpr int kMaxBiasedExp = 31;

float ChannelStep(int biasedExp)
{
    return std::exp2(static_cast<float>(biasedExp - kExpBias - kMantissaBits));
}
} // namespace

std::uint32_t EncodeRgb9e5(const Vec3d& color)
{
    const float r = std::clamp(color.X, 0.0f, kRgb9e5Max);
    const float g = std::clamp(color.Y, 0.0f, kRgb9e5Max);
    const float b = std::clamp(color.Z, 0.0f, kRgb9e5Max);
    const float brightest = std::max(r, std::max(g, b));
    if (brightest <= 0.0f)
        return 0;

    int biasedExp = std::clamp(static_cast<int>(std::floor(std::log2(brightest))) + 1 + kExpBias, 0, kMaxBiasedExp);
    // Rounding can carry the largest mantissa to 2^9; renormalize once.
    if (std::lround(brightest / ChannelStep(biasedExp)) == (1 << kMantissaBits) && biasedExp < kMaxBiasedExp)
        ++biasedExp;

    const auto mantissa = [step = ChannelStep(biasedExp)](float value) {
        return static_cast<std::uint32_t>(std::min(std::lround(value / step), (1L << kMantissaBits) - 1));
    };
    return mantissa(r) | (mantissa(g) << kMantissaBits) | (mantissa(b) << (2 * kMantissaBits))
         | (static_cast<std::uint32_t>(biasedExp) << (3 * kMantissaBits));
}

Vec3d DecodeRgb9e5(std::uint32_t packed)
{
    constexpr std::uint32_t kMantissa = (1u << kMantissaBits) - 1;
    return Vec3d(static_cast<float>(packed & kMantissa), static_cast<float>((packed >> kMantissaBits) & kMantissa),
                 static_cast<float>((packed >> (2 * kMantissaBits)) & kMantissa))
         * ChannelStep(static_cast<int>(packed >> (3 * kMantissaBits)));
}
