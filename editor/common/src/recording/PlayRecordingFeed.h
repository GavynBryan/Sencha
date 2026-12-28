#pragma once

#include <cstdint>

class PlayRecordingReader;

// A recording of play that may still be growing: one a game writes, or one made as it is watched.
class PlayRecordingFeed
{
public:
    virtual ~PlayRecordingFeed() = default;

    enum class Added : std::uint8_t
    {
        Nothing,
        More,
        // Another recording is in its place, from its beginning.
        Another,
    };
    // Takes what was added since the last call.
    virtual Added ReadOn() = 0;
    [[nodiscard]] virtual const PlayRecordingReader& Recording() const = 0;

    // Whether it goes on when it is asked to. A game's goes on by itself.
    [[nodiscard]] virtual bool CanGoOn() const { return false; }
    virtual void GoOn(std::uint64_t /*ticks*/) {}
    // To the next thing that happens, or as far as it looks for one. Answers whether anything did.
    virtual bool GoOnToNext() { return false; }
};
