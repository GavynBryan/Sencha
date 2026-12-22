#pragma once

#include <cstdint>

// 5 ms at the mixer's rate: short enough to seem at once, long enough not to click.
inline constexpr std::uint32_t kFadeFrames = 240;

// A level that reaches each new target in a straight line over a set number of
// frames, so a change is never heard as a click.
class LinearRamp
{
public:
    LinearRamp() = default;
    explicit LinearRamp(float value)
        : Current(value)
        , Target(value)
    {
    }

    void SetTarget(float target, std::uint32_t frames)
    {
        if (target == Target)
            return;
        Target = target;
        Remaining = frames;
        Step = frames > 0 ? (target - Current) / static_cast<float>(frames) : 0.0f;
        if (frames == 0)
            Current = target;
    }

    // The level for this frame; the one after is a step nearer the target.
    float Take()
    {
        const float level = Current;
        if (Remaining > 0)
            Current = --Remaining == 0 ? Target : Current + Step;
        return level;
    }

    // Arrives at once.
    void Finish()
    {
        Current = Target;
        Remaining = 0;
    }

    [[nodiscard]] bool IsSettled() const { return Remaining == 0; }
    [[nodiscard]] bool IsSettledAtZero() const { return IsSettled() && Current == 0.0f; }

private:
    float Current = 0.0f;
    float Target = 0.0f;
    float Step = 0.0f;
    std::uint32_t Remaining = 0;
};
