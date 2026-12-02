#pragma once

#include <cstdint>

// One-dimensional gradient noise: smooth, zero at every whole x, within [-1, 1].
// Each (seed, channel) pair is its own curve, a stateless function of x.
[[nodiscard]] double GradientNoise(std::uint64_t seed, std::uint64_t channel, double x);

// GradientNoise at `to` less GradientNoise at `from`, exactly, fetching each
// lattice gradient once when both lie in one cell.
[[nodiscard]] double GradientNoiseChange(std::uint64_t seed, std::uint64_t channel, double from, double to);
