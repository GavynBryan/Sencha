#pragma once

#include "ClipReader.h"
#include "LinearRamp.h"
#include "LowPassFilter.h"
#include "PeakLimiter.h"

#include <cstdint>
#include <span>
#include <vector>

// At or above this a voice is not filtered at all.
inline constexpr float kUnfilteredHz = 20000.0f;

struct VoiceSettings
{
    float Gain = 1.0f;
    float Pan = 0.0f; // -1 left, 0 centre, 1 right
    float Pitch = 1.0f; // 2 is an octave up and twice as fast
    float LowPassHz = kUnfilteredHz;
};

// Turns the sounds in its voices into one stereo stream. Knows nothing of devices,
// files, buses or entities, takes no lock, and allocates only when constructed.
// The caller chooses the voice and keeps its clip alive until IsSounding is false.
// Docs: docs/audio/mixer.md.
class AudioMixer
{
public:
    static constexpr std::uint32_t kSampleRate = 48000;

    explicit AudioMixer(std::uint32_t voiceCount);

    // False when the voice is still sounding or the clip cannot be played.
    [[nodiscard]] bool Start(std::uint32_t voice, const AudioClip& clip, bool looping, const VoiceSettings& settings);
    // Gain, pan and filter glide to their new values; pitch changes at once.
    void Set(std::uint32_t voice, const VoiceSettings& settings);
    // Fades out over a few milliseconds, keeping its place when paused.
    void SetPaused(std::uint32_t voice, bool paused);
    void Stop(std::uint32_t voice);

    [[nodiscard]] bool IsSounding(std::uint32_t voice) const;

    // Fills interleaved left and right, whatever the length.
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
        ClipReader Clip;
        double Step = 1.0;
        LinearRamp Fade;
        LinearRamp GainLeft;
        LinearRamp GainRight;
        LinearRamp FilterCoefficient;
        // Once a voice is filtered it stays so, opening and closing by its cutoff alone.
        bool Filtered = false;
        StereoSample LastRead;
        LowPassFilter FilterLeft;
        LowPassFilter FilterRight;
    };

    static void ApplySettings(Voice& voice, const VoiceSettings& settings, std::uint32_t glideFrames);
    static void MixVoice(Voice& voice, std::span<float> stereo);
    static StereoSample ReadFiltered(Voice& voice);
    // Faded all the way out, so there is nothing to mix and no place to lose.
    [[nodiscard]] static bool IsFadedOut(const Voice& voice);

    std::vector<Voice> Voices;
    PeakLimiter Limiter;
};
