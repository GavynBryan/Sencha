#pragma once

#include "ClipReader.h"
#include "LinearRamp.h"
#include "LowPassFilter.h"
#include "PeakLimiter.h"
#include "RoomEffect.h"
#include "StereoSample.h"
#include "StreamReader.h"

#include <audio/AudioVoice.h>

#include <array>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

// Turns the sounds in its voices into one stereo stream. Knows nothing of devices,
// files, buses or entities, takes no lock, and allocates only when constructed.
// The caller chooses the voice and keeps what it plays alive until IsSounding is false.
// Docs: docs/audio/mixer.md.
class AudioMixer
{
public:
    static constexpr std::uint32_t kSampleRate = 48000;

    explicit AudioMixer(std::uint32_t voiceCount);

    // False when the voice is still sounding or the clips cannot be played.
    [[nodiscard]] bool Start(std::uint32_t voice, const SoundClips& clips, const VoiceSettings& settings);
    // `stream` is mono or stereo. False when the voice is still sounding.
    [[nodiscard]] bool Start(std::uint32_t voice, SampleRing& stream, const VoiceSettings& settings);
    // Gain, pan and filter glide to their new values; pitch changes at once.
    // At pitch 0 a sound stands still, silent.
    void Set(std::uint32_t voice, const VoiceSettings& settings);
    // Fades out and keeps its place, or fades in from it.
    void SetPaused(std::uint32_t voice, bool paused);
    // Goes to the end clip from wherever it is, or stops when there is none.
    void LetGo(std::uint32_t voice);
    // Fades out; the voice goes on sounding until a Render has finished the fade.
    void Stop(std::uint32_t voice);

    [[nodiscard]] bool IsSounding(std::uint32_t voice) const;

    // The room every voice with a RoomShare is in.
    void SetRoom(const RoomSound& room) { Room.SetRoom(room); }
    void SetRoomLevel(float gain, float lowPassHz) { Room.SetLevel(gain, lowPassHz); }

    // Fills interleaved left and right, any whole number of frames.
    void Render(std::span<float> stereo);

private:
    enum class VoicePhase : std::uint8_t
    {
        Free,
        Playing,
        Paused,
        Stopping,
    };

    struct Voice
    {
        VoicePhase Phase = VoicePhase::Free;
        std::variant<ClipReader, StreamReader> Source;
        const AudioClip* EndClip = nullptr;
        bool WasLetGo = false;
        // What LetGo left behind, heard until the end clip has faded in over it.
        ClipReader Leaving;
        LinearRamp EndClipShare;
        double Step = 1.0;
        LinearRamp Fade;
        LinearRamp GainLeft;
        LinearRamp GainRight;
        LinearRamp RoomShare;
        LinearRamp FilterCoefficient;
        // Never goes back to false: taking the filter away mid-sound would click.
        bool Filtered = false;
        StereoSample LastRead;
        LowPassFilter FilterLeft;
        LowPassFilter FilterRight;
    };

    static void Begin(Voice& voice, std::variant<ClipReader, StreamReader> source, const VoiceSettings& settings);
    static void ApplySettings(Voice& voice, const VoiceSettings& requested, std::uint32_t glideFrames);
    void RenderPart(std::span<float> stereo);
    void MixVoice(Voice& voice, std::span<float> stereo);
    static StereoSample ReadSource(Voice& voice);
    static StereoSample ReadFiltered(Voice& voice);
    // Keeps a voice nobody can hear in time with the rest, at no cost per frame.
    static void PassSilently(Voice& voice, std::size_t frames);
    [[nodiscard]] static bool IsSilent(const Voice& voice);
    [[nodiscard]] static bool IsOver(const Voice& voice);
    // Faded all the way out, so there is nothing to mix and no place to lose.
    [[nodiscard]] static bool IsFadedOut(const Voice& voice);

    static constexpr std::size_t kPartFrames = 512;

    std::vector<Voice> Voices;
    std::array<float, kPartFrames> SentToRoom{};
    RoomEffect Room;
    PeakLimiter Limiter;
};
