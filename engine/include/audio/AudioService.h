#pragma once

#include <audio/AudioBus.h>
#include <audio/AudioClip.h>
#include <audio/AudioVoice.h>
#include <audio/RoomSound.h>
#include <core/config/AudioConfig.h>
#include <core/logging/LoggingProvider.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class SampleRing;

// A bus the player may turn down, as the options page shows it.
struct BusSlider
{
    std::string Bus;
    std::string Label;
    std::string Setting; // what its saved setting is called, no two alike
};

// Something done to a bus for now, over its own volume and low pass.
struct BusChange
{
    std::string Bus;
    float Gain = 1.0f;
    float LowPassHz = kUnfilteredHz;
    float Pitch = 1.0f; // multiplies each sound's own
};

struct PlayParams
{
    std::string_view Bus     = "Engine";
    float            Gain    = 1.0f;   // [0, 1]
    float            Pan     = 0.0f;   // [-1 left, 0 center, +1 right]
    float            Pitch   = 1.0f;   // 2 is an octave up and twice as fast
    float            LowPassHz = kUnfilteredHz; // muffled above this
    float            RoomShare = 0.0f; // how loud the room hears it, on a bus that rings
    std::uint8_t     Priority = 0;     // higher is kept when there is not room for all
    bool             Looping = false;
    float            LoopBeginsAt = 0.0f; // share of a loop with no Start passed over at first, 0 to 1
    VoiceId          Replaces{};       // stops once this has a voice, and not if it gets none
    // Heard before and after the clip, as one recording. Of its sample rate and channels.
    std::shared_ptr<const AudioClip> Start{};
    std::shared_ptr<const AudioClip> End{};
};

// Plays clips on named buses. Each bus has a volume, a mute and a limit on how many
// sounds it plays at once, with its own answer to one too many. Main thread only; the
// mixing runs on the device's thread. "Engine" is built in: one sound, further ones
// refused. Docs: docs/audio/runtime.md.
class AudioService
{
public:
    // Past this many, the least important go silent until there is room, keeping time.
    static constexpr std::uint32_t kMostSoundsHeard = 64;

    AudioService(LoggingProvider& logging, const EngineAudioConfig& config);
    ~AudioService();

    AudioService(const AudioService&) = delete;
    AudioService& operator=(const AudioService&) = delete;
    AudioService(AudioService&&) = delete;
    AudioService& operator=(AudioService&&) = delete;

    // Whether anything can be heard.
    [[nodiscard]] bool IsValid() const;

    // -- Playback -------------------------------------------------------------

    // Starts `clip` on the bus in `params`, and shares its clips until the sound is over. An
    // invalid id when there is no device, the bus is full and refuses, too many of its
    // sounds are still fading, or a clip or the bus is no good. `clipId` is for the log.
    [[nodiscard]] VoiceId Play(AudioClipKey clipId, std::shared_ptr<const AudioClip> clip,
                               const PlayParams& params = {});

    // The same for a sound still being decoded, silent while it runs dry and over once all written is
    // heard. The start, end and looping in `params` are ignored. Engine only: SampleRing is private.
    [[nodiscard]] VoiceId PlayStream(std::shared_ptr<SampleRing> stream, const PlayParams& params = {});

    // The id is spent at once; what is heard fades over a few milliseconds. No-op for an
    // id that is not playing.
    void Stop(VoiceId voice);

    // Lets go of a sound: its end clip starts in the next block mixed and the id lasts as
    // long as that does. With no end clip this is Stop. No-op for an id that is not playing.
    void LetGo(VoiceId voice);

    // Pause the voice. No-op if the voice is not currently Playing.
    void Pause(VoiceId voice);

    // Resume a paused voice. No-op if the voice is not currently Paused.
    void Resume(VoiceId voice);

    // For a sound that moves, or whose listener does, or whose time runs at another speed.
    // Heard by the next Tick. No-op for an id that is not playing. The bus's low pass still counts.
    void Set(VoiceId voice, const VoiceSettings& settings);

    // -- Bus controls ---------------------------------------------------------

    [[nodiscard]] bool HasBus(std::string_view busName) const;
    // Returns false if `busName` does not exist.
    bool SetBusVolume(std::string_view busName, float volume);
    bool SetBusMuted(std::string_view busName, bool muted);

    [[nodiscard]] float GetBusVolume(std::string_view busName) const;
    [[nodiscard]] bool  IsBusMuted(std::string_view busName)   const;

    // The player's volume for one bus and those under it, multiplied over the game's. What a
    // slider's setting writes: change that, and not this, for a choice that is shown and kept.
    bool SetPlayerVolume(std::string_view busName, float volume);
    [[nodiscard]] float GetPlayerVolume(std::string_view busName) const;
    // The buses the game gives the player a slider for.
    [[nodiscard]] const std::vector<BusSlider>& BusSliders() const;

    // The temporary changes in force, in place of the last ones given. Those for one bus multiply, and
    // the lowest low pass wins. Heard by the next Tick. MixFader calls this; anything else holds a mix state.
    void SetBusChanges(std::span<const BusChange> changes);

    // Whether any bus rings. When none does, SetRoom is not heard.
    [[nodiscard]] bool HasRoom() const;
    // What the room the listener is in adds to the bus that rings, and to those under it. Glides there.
    void SetRoom(const RoomSound& room);
    [[nodiscard]] const RoomSound& GetRoom() const;
    // Multiplied over what every room adds: 0 for none, 1 as measured.
    void SetRoomStrength(float strength);

    // Silent while the window has no focus, when the player asks for that. Sounds keep time.
    void SetMuteUnfocused(bool mute);
    void SetWindowFocused(bool focused);

    // The player's own volume, multiplied over every bus.
    //
    // Distinct from a bus volume because the two belong to different people: a
    // bus is the game's mix -- how loud its music sits against its effects --
    // and this is how loud the player wants all of it. A master slider that
    // wrote bus volumes would overwrite that mix and have nothing to restore it
    // from.
    void SetMasterVolume(float volume);
    [[nodiscard]] float GetMasterVolume() const;

    // -- Per-frame update -----------------------------------------------------

    // Once a frame: forgets sounds that have ended, and chooses which of the rest are heard.
    void Tick();

    // -- Voice state queries --------------------------------------------------

    [[nodiscard]] bool       IsPlaying(VoiceId voice) const;
    [[nodiscard]] bool       IsPaused(VoiceId voice)  const;
    [[nodiscard]] VoiceState GetState(VoiceId voice)  const;
    // False for one playing silently: too quiet, muted, paused, at pitch 0 or crowded out.
    [[nodiscard]] bool       IsHeard(VoiceId voice)   const;
    // What the mixer cuts the sound above. 0 for an id that is not playing.
    [[nodiscard]] float      GetLowPassHz(VoiceId voice) const;

private:
    struct State;

    std::unique_ptr<State> Impl;
};
