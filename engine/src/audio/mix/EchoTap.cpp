#include "EchoTap.h"

#include <math/FiniteOr.h>

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kDelayChangeSeconds = 0.03f;
}

EchoTap::EchoTap(float sampleRate, float longestSeconds)
    : SampleRate(sampleRate)
    , Heard(std::max<std::size_t>(1, static_cast<std::size_t>(sampleRate * longestSeconds)))
{
}

void EchoTap::Set(float delaySeconds, float level, std::uint32_t glideFrames)
{
    const float wantedLevel = std::clamp(FiniteOr(level, 0.0f), 0.0f, 1.0f);
    const float frames = std::round(FiniteOr(delaySeconds, 0.0f) * SampleRate);
    if (wantedLevel > 0.0f)
        Wanted = static_cast<std::size_t>(std::clamp(frames, 1.0f, static_cast<float>(Heard.Frames())));
    if (Level.IsSettledAtZero())
        From = To = Wanted;
    Level.SetTarget(wantedLevel, glideFrames);
}

float EchoTap::Process(float sample)
{
    if (ShareOfTo.IsSettled())
    {
        From = To;
        if (Wanted != To)
        {
            To = Wanted;
            ShareOfTo = LinearRamp(0.0f);
            ShareOfTo.SetTarget(1.0f, static_cast<std::uint32_t>(SampleRate * kDelayChangeSeconds));
        }
    }
    const float echo = std::lerp(Heard.Ago(From), Heard.Ago(To), ShareOfTo.Take());
    Heard.Push(sample);
    return echo * Level.Take();
}
