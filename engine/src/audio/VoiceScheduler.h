#pragma once

#include <cstdint>
#include <span>
#include <vector>

// The least gain anyone hears.
inline constexpr float kQuietestHeard = 0.001f; // 60 dB down

// How one playing sound asks to be heard.
struct VoiceBid
{
    std::uint8_t Priority = 0; // higher goes first
    float Loudness = 0.0f;     // the gain it would be mixed at
    bool Heard = false;        // whether it was heard last time; Choose writes the new answer
};

// Decides which sounds are worth mixing when more are playing than can be. A sound too
// quiet to hear never is. The rest go by priority, then by loudness.
// Docs: docs/audio/runtime.md, "When too much plays at once".
class VoiceScheduler
{
public:
    explicit VoiceScheduler(std::uint32_t mostHeard) : MostHeard(mostHeard) {}

    // Returns how many could have been heard and were not.
    std::uint32_t Choose(std::span<VoiceBid> bids);

private:
    std::uint32_t MostHeard = 0;
    std::vector<std::uint32_t> Audible; // kept between calls so it stops allocating
};
