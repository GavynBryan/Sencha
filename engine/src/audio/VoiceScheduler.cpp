#include "VoiceScheduler.h"

#include <algorithm>

namespace
{
    constexpr float kQuietestHeard = 0.001f; // 60 dB down

    // Two sounds of nearly the same loudness would otherwise swap places every frame.
    constexpr float kHeardAdvantage = 1.25f;

    float LoudnessInRanking(const VoiceBid& bid)
    {
        return bid.Heard ? bid.Loudness * kHeardAdvantage : bid.Loudness;
    }
}

std::uint32_t VoiceScheduler::Choose(std::span<VoiceBid> bids)
{
    Audible.clear();
    for (std::uint32_t index = 0; index < bids.size(); ++index)
        if (bids[index].Loudness >= kQuietestHeard)
            Audible.push_back(index);

    const auto goesFirst = [&](std::uint32_t left, std::uint32_t right) {
        if (bids[left].Priority != bids[right].Priority)
            return bids[left].Priority > bids[right].Priority;
        const float leftLoudness = LoudnessInRanking(bids[left]);
        const float rightLoudness = LoudnessInRanking(bids[right]);
        return leftLoudness != rightLoudness ? leftLoudness > rightLoudness : left < right;
    };
    const std::size_t heard = std::min<std::size_t>(Audible.size(), MostHeard);
    if (heard < Audible.size())
        std::ranges::nth_element(Audible, Audible.begin() + static_cast<std::ptrdiff_t>(heard), goesFirst);

    for (VoiceBid& bid : bids)
        bid.Heard = false;
    for (const std::uint32_t index : std::span(Audible).first(heard))
        bids[index].Heard = true;
    return static_cast<std::uint32_t>(Audible.size() - heard);
}
