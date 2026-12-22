#pragma once

// How much of a fade `seconds` covers. All of it when it takes no time.
[[nodiscard]] inline float ShareOfFade(double seconds, float fadeSeconds)
{
    return fadeSeconds > 0.0f ? static_cast<float>(seconds) / fadeSeconds : 1.0f;
}
