#pragma once

#include <audio/LowPass.h>
#include <core/handle/Handle.h>

#include <cstdint>

//=============================================================================
// VoiceId
//
// What AudioService::Play() returns. Spent once the sound ends or is stopped,
// and never reaches a later one. Transient, never persisted.
//
// A null VoiceId means "invalid / not playing". Check IsValid() before passing
// to any AudioService method.
//=============================================================================
using VoiceId = Handle<struct VoiceTag>;

//=============================================================================
// AudioClipKey
//
// Diagnostic token identifying which clip a voice is playing — in practice
// the AudioClipHandle index. Not an asset identity: the stable, persisted
// AssetId lives in core/assets/AssetId.h (docs/assets/pipeline.md,
// Decision A) and has nothing to do with voice bookkeeping.
//=============================================================================
struct AudioClipKey
{
    uint32_t Value = 0;

    bool operator==(const AudioClipKey&) const = default;
    explicit operator bool() const { return Value != 0; }
};

//=============================================================================
// VoiceState
//
// Idle for an id whose sound has ended, been stopped or never started.
//=============================================================================
enum class VoiceState : uint8_t
{
    Idle,
    Playing,
    Paused,
};

// How a sound is mixed, and what may change while it plays.
struct VoiceSettings
{
    float Gain = 1.0f;
    float Pan = 0.0f; // -1 left, 0 centre, 1 right
    float Pitch = 1.0f; // 2 is an octave up and twice as fast
    float LowPassHz = kUnfilteredHz;
    float RoomShare = 0.0f; // how loud the room hears it, apart from Gain
};
