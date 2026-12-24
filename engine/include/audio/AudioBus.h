#pragma once

#include <audio/LowPass.h>

#include <cstdint>
#include <optional>
#include <string>

//=============================================================================
// VoiceStealPolicy
//
// Determines what AudioService does when a bus is full and a new voice is
// requested. StealOldest replaces the earliest started of its least
// important voices, unless the new one is less important still.
// Reject silently drops the request and returns an invalid VoiceId.
//=============================================================================
enum class VoiceStealPolicy : uint8_t
{
    Reject,
    StealOldest,
};

//=============================================================================
// AudioBus
//
// A named pool of voices with a shared volume and mute state. Buses are
// configured at startup (via EngineAudioConfig) and remain fixed for the
// lifetime of AudioService. Game code refers to buses by name through
// AudioService; it does not hold AudioBus pointers directly.
//
// MaxVoices == 0 is invalid. A bus with MaxVoices == 1 is appropriate for
// music and dialogue where only one track should play at a time.
//=============================================================================
struct AudioBus
{
    std::string      Name;
    uint8_t          MaxVoices   = 0;
    float            Volume      = 1.0f;
    bool             Muted       = false;
    VoiceStealPolicy StealPolicy = VoiceStealPolicy::Reject;
    std::optional<std::uint32_t> Parent{}; // always before it, so the tree has no rings
    float            LowPassHz   = kUnfilteredHz;
    bool             Rings       = false; // the room is heard on it and on those under it; one bus at most
    float            PlayerVolume = 1.0f;  // the player's, over the game's own Volume
    std::string      SliderLabel{};
    // What the mix states in force come to.
    float            ChangeGain  = 1.0f;
    float            ChangeLowPassHz = kUnfilteredHz;
    float            ChangePitch = 1.0f;
};
