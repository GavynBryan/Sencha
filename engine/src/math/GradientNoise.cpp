#include <math/GradientNoise.h>

#include <core/hash/SplitMix64.h>

#include <algorithm>
#include <cmath>

namespace
{
// A lattice gradient in [-1, 1], fixed by the seed, the channel and the lattice point.
double LatticeGradient(std::uint64_t seed, std::uint64_t channel, std::int64_t lattice)
{
    std::uint64_t state = seed ^ (channel << 56) ^ static_cast<std::uint64_t>(lattice);
    (void)SplitMix64(state);
    return static_cast<double>(SplitMix64(state) >> 11) * (2.0 / 9007199254740992.0) - 1.0;
}

// The noise a fraction `f` across the cell whose ends have gradients `near` and `far`.
double WithinCell(double near, double far, double f)
{
    const double u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    const double rising = near * f;
    const double falling = far * (f - 1.0);
    return std::clamp(2.0 * (rising + (falling - rising) * u), -1.0, 1.0);
}
} // namespace

double GradientNoise(std::uint64_t seed, std::uint64_t channel, double x)
{
    const double floor = std::floor(x);
    const auto lattice = static_cast<std::int64_t>(floor);
    return WithinCell(LatticeGradient(seed, channel, lattice), LatticeGradient(seed, channel, lattice + 1), x - floor);
}

double GradientNoiseChange(std::uint64_t seed, std::uint64_t channel, double from, double to)
{
    const double floor = std::floor(from);
    if (std::floor(to) != floor)
        return GradientNoise(seed, channel, to) - GradientNoise(seed, channel, from);
    const auto lattice = static_cast<std::int64_t>(floor);
    const double near = LatticeGradient(seed, channel, lattice);
    const double far = LatticeGradient(seed, channel, lattice + 1);
    return WithinCell(near, far, to - floor) - WithinCell(near, far, from - floor);
}
