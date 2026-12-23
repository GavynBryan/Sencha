#pragma once

inline constexpr float kLongestEchoSeconds = 1.0f; // from a wall 170 m away; a longer one is held to it

// What a room adds to the sounds in it. Docs: docs/audio/mixer.md, "Ringing and echo".
struct RoomSound
{
    float RingSeconds = 0.0f;   // for low sounds to fall by 60 dB
    float RingHighShare = 1.0f; // the share of RingSeconds that sounds at kHighsHz ring for
    float RingLevel = 0.0f;     // how loud all of the ringing is together, against what made it
    float EchoSeconds = 0.0f;   // until one distinct echo
    float EchoLevel = 0.0f;

    friend bool operator==(const RoomSound&, const RoomSound&) = default;
};
