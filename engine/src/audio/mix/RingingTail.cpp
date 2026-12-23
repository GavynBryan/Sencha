#include "RingingTail.h"

#include <audio/LowPass.h>
#include <math/FiniteOr.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <span>

namespace
{
    // In frames at 48 kHz, 30 to 65 ms. No two share a divisor, so their repeats do not line up into a note.
    constexpr std::array<std::size_t, 8> kLineFrames{ 1433, 1601, 1867, 2053, 2251, 2399, 2797, 3109 };
    constexpr std::array<std::size_t, 4> kSmearFrames{ 211, 337, 487, 613 };
    constexpr float kSmearShare = 0.6f;

    // Each side hears the lines with signs of its own, which is what makes the ringing wide.
    constexpr std::array<float, 8> kEnterSigns{ 1, -1, 1, 1, -1, 1, -1, -1 };
    constexpr std::array<float, 8> kLeftSigns{ 1, 1, -1, 1, -1, -1, 1, -1 };
    constexpr std::array<float, 8> kRightSigns{ 1, -1, -1, 1, 1, -1, -1, 1 };

    // One line's share of a sound's level when all eight together hold its energy: 1 / sqrt(8).
    constexpr float kShareEach = 0.35355339f;

    constexpr float kLongestSeconds = 20.0f;
    constexpr float kShortestSeconds = 0.01f;
    constexpr float kLowestHighShare = 0.05f;
    constexpr float kLoudestLevel = 4.0f;
    constexpr float kMostDulling = 0.9999f; // at 1 a line would hold its last sample for ever
    constexpr float kQuietest = 1.0e-7f; // 140 dB down

    constexpr bool ShareNoDivisor(std::span<const std::size_t> lengths)
    {
        for (std::size_t a = 0; a < lengths.size(); ++a)
            for (std::size_t b = a + 1; b < lengths.size(); ++b)
                if (std::gcd(lengths[a], lengths[b]) != 1)
                    return false;
        return true;
    }
    static_assert(ShareNoDivisor(kLineFrames));

    // What is left after `seconds` of ringing that falls 60 dB in `ringSeconds`.
    float LeftAfter(float seconds, float ringSeconds)
    {
        return std::pow(10.0f, -3.0f * seconds / ringSeconds);
    }

    // How much of its last sample a one-pole low pass keeps, for sounds at kHighsHz to come out at `share`
    // of their level: the smaller root of |H(f)| = share.
    float DullingFor(float share, float sampleRate)
    {
        if (share >= 1.0f)
            return 0.0f;
        const float turn = std::cos(2.0f * std::numbers::pi_v<float> * kHighsHz / sampleRate);
        const float energy = share * share;
        const float half = (1.0f - energy * turn) / (1.0f - energy);
        return std::min(1.0f / (half + std::sqrt(half * half - 1.0f)), kMostDulling);
    }

    // Mixes every line into every other, and leaves the energy of them all together as it was.
    void Exchange(std::array<float, 8>& lines)
    {
        for (std::size_t apart = 1; apart < lines.size(); apart *= 2)
            for (std::size_t i = 0; i < lines.size(); ++i)
                if ((i & apart) == 0)
                {
                    const float a = lines[i];
                    const float b = lines[i + apart];
                    lines[i] = a + b;
                    lines[i + apart] = a - b;
                }
        for (float& line : lines)
            line *= kShareEach;
    }
}

RingingTail::RingingTail(float sampleRate)
    : SampleRate(sampleRate)
{
    const auto framesAt = [&](std::size_t frames)
    { return static_cast<std::size_t>(static_cast<float>(frames) * sampleRate / 48000.0f); };
    for (const std::size_t frames : kSmearFrames)
    {
        Smears.emplace_back(framesAt(frames));
        LongestMemory += framesAt(frames);
    }
    for (const std::size_t frames : kLineFrames)
        Lines.push_back({ .Delay = SampleDelay(framesAt(frames)), .Kept = {}, .Dulling = {} });
    LongestMemory += Lines.back().Delay.Frames();
    QuietFrames = LongestMemory;
    Set({}, 0);
}

void RingingTail::Set(const RingingSettings& settings, std::uint32_t glideFrames)
{
    const float seconds = std::clamp(FiniteOr(settings.Seconds, 0.0f), kShortestSeconds, kLongestSeconds);
    const float highSeconds = seconds * std::clamp(FiniteOr(settings.HighShare, 1.0f), kLowestHighShare, 1.0f);
    float energyKept = 0.0f;
    for (Line& line : Lines)
    {
        const float passSeconds = static_cast<float>(line.Delay.Frames()) / SampleRate;
        const float kept = LeftAfter(passSeconds, seconds);
        const float highs = LeftAfter(passSeconds, highSeconds) / kept;
        line.Kept.SetTarget(kept, glideFrames);
        line.Dulling.SetTarget(DullingFor(highs, SampleRate), glideFrames);
        energyKept += kept * kept / static_cast<float>(kLines);
    }
    // All the passes together come to 1 / (1 - energyKept) of what went in.
    const float level = std::clamp(FiniteOr(settings.Level, 0.0f), 0.0f, kLoudestLevel);
    EnteringLevel.SetTarget(level * std::sqrt(1.0f - energyKept), glideFrames);
}

StereoSample RingingTail::Process(float sample)
{
    const float entering = sample * EnteringLevel.Take();
    if (IsQuiet() && std::abs(entering) < kQuietest)
        return {};

    Pass heard;
    float loudest = std::abs(entering);
    StereoSample out;
    for (std::size_t i = 0; i < kLines; ++i)
    {
        heard[i] = Lines[i].Delay.Oldest();
        loudest = std::max(loudest, std::abs(heard[i]));
        out.Left += heard[i] * kLeftSigns[i];
        out.Right += heard[i] * kRightSigns[i];
    }
    QuietFrames = loudest < kQuietest ? QuietFrames + 1 : 0;
    SendRoundAgain(heard, Smear(entering));

    constexpr float kHalfEach = std::numbers::sqrt2_v<float> * 0.5f;
    return { .Left = out.Left * kHalfEach, .Right = out.Right * kHalfEach };
}

// Spreads one click over a few hundredths of a second and changes no pitch's loudness.
float RingingTail::Smear(float sample)
{
    for (SampleDelay& delay : Smears)
    {
        const float before = delay.Oldest();
        const float kept = sample + before * kSmearShare;
        delay.Push(kept);
        sample = before - kept * kSmearShare;
    }
    return sample;
}

void RingingTail::SendRoundAgain(const Pass& heard, float entering)
{
    Pass going;
    for (std::size_t i = 0; i < kLines; ++i)
    {
        Line& line = Lines[i];
        // Never louder at any pitch, wherever the glide is, so what goes round cannot grow.
        line.Dulled = std::lerp(heard[i], line.Dulled, line.Dulling.Take());
        going[i] = line.Dulled * line.Kept.Take();
    }
    Exchange(going);
    for (std::size_t i = 0; i < kLines; ++i)
        Lines[i].Delay.Push(going[i] + entering * kEnterSigns[i] * kShareEach);
}
