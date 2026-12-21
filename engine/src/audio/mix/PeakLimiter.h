#pragma once

#include <array>
#include <cstddef>
#include <span>

// Holds a stereo mix at or under a ceiling by turning it down just before a peak
// arrives, which takes looking ahead: what comes out is kDelayFrames behind what
// went in. Quieter sound passes through unchanged.
class PeakLimiter
{
public:
    static constexpr std::size_t kWindowFrames = 64;
    static constexpr std::size_t kDelayFrames = kWindowFrames - 1;
    static constexpr float kCeiling = 0.98f;

    explicit PeakLimiter(float sampleRate);

    // Interleaved left and right, in place.
    void Process(std::span<float> stereo);

private:
    struct Frame
    {
        float Left = 0.0f;
        float Right = 0.0f;
    };

    [[nodiscard]] float GainFor(const Frame& incoming);

    std::array<Frame, kWindowFrames> Delayed{};
    std::array<float, kWindowFrames> Needed{};
    std::array<float, kWindowFrames> Held{};
    std::size_t Cursor = 0;
    float Recovering = 1.0f;
    float RecoveryPerFrame;
};
