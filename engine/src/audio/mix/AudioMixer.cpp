#include "AudioMixer.h"

#include <math/FiniteOr.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
    static_assert(kFadeFrames == AudioMixer::kSampleRate / 200);
    constexpr float kHighestPitch = 8.0f;
    constexpr float kHighestGain = 16.0f;
    constexpr std::uint32_t kSettingsGlideFrames = AudioMixer::kSampleRate / 100; // 10 ms

    struct SideGains
    {
        float Left = 0.0f;
        float Right = 0.0f;
    };

    // One mono sound spread across two sides keeps the same loudness wherever it
    // sits. A stereo clip already fills both, so panning only turns one side down.
    SideGains SpreadGain(float gain, float pan, bool mono)
    {
        const float angle = (std::clamp(pan, -1.0f, 1.0f) + 1.0f) * std::numbers::pi_v<float> * 0.25f;
        SideGains sides{ std::cos(angle), std::sin(angle) };
        if (!mono)
        {
            sides.Left = std::min(1.0f, sides.Left * std::numbers::sqrt2_v<float>);
            sides.Right = std::min(1.0f, sides.Right * std::numbers::sqrt2_v<float>);
        }
        const float level = std::clamp(gain, 0.0f, kHighestGain);
        // The cosine of a quarter turn is a hair under zero in floating point.
        return { std::max(0.0f, sides.Left) * level, std::max(0.0f, sides.Right) * level };
    }

    // A number that is not one would stay in a filter for good and silence the whole mix.
    VoiceSettings FiniteSettings(const VoiceSettings& settings)
    {
        return { .Gain = FiniteOr(settings.Gain, 0.0f),
                 .Pan = FiniteOr(settings.Pan, 0.0f),
                 .Pitch = FiniteOr(settings.Pitch, 1.0f),
                 .LowPassHz = FiniteOr(settings.LowPassHz, kUnfilteredHz),
                 .RoomShare = FiniteOr(settings.RoomShare, 0.0f) };
    }

    bool IsMono(const std::variant<ClipReader, StreamReader>& source)
    {
        return std::visit([](const auto& reader) { return reader.IsMono(); }, source);
    }

    bool IsAtEnd(const std::variant<ClipReader, StreamReader>& source)
    {
        return std::visit([](const auto& reader) { return reader.IsAtEnd(); }, source);
    }

    float FilterCoefficientFor(float cutoffHz)
    {
        return LowPassFilter::CoefficientFor(cutoffHz, static_cast<float>(AudioMixer::kSampleRate));
    }
}

AudioMixer::AudioMixer(std::uint32_t voiceCount)
    : Voices(voiceCount)
    , Room(static_cast<float>(kSampleRate))
    , Limiter(static_cast<float>(kSampleRate))
{
}

bool AudioMixer::Start(std::uint32_t voice, const SoundClips& clips, const VoiceSettings& settings)
{
    if (voice >= Voices.size() || IsSounding(voice) || !clips.IsPlayable())
        return false;
    Begin(Voices[voice], ClipReader(clips), settings);
    Voices[voice].EndClip = clips.End;
    if (clips.LoopBeginsAt > 0.0f)
    {
        Voices[voice].Fade = LinearRamp(0.0f);
        Voices[voice].Fade.SetTarget(1.0f, kFadeFrames); // it begins mid-wave, which would click
    }
    return true;
}

bool AudioMixer::Start(std::uint32_t voice, SampleRing& stream, const VoiceSettings& settings)
{
    if (voice >= Voices.size() || IsSounding(voice))
        return false;
    Begin(Voices[voice], StreamReader(stream), settings);
    return true;
}

void AudioMixer::Begin(Voice& voice, std::variant<ClipReader, StreamReader> source, const VoiceSettings& settings)
{
    voice = Voice{};
    voice.Phase = VoicePhase::Playing;
    voice.Source = source;
    voice.Fade = LinearRamp(1.0f);
    voice.FilterCoefficient = LinearRamp(FilterCoefficientFor(kUnfilteredHz));
    ApplySettings(voice, settings, 0);
}

void AudioMixer::Set(std::uint32_t voice, const VoiceSettings& settings)
{
    if (IsSounding(voice))
        ApplySettings(Voices[voice], settings, kSettingsGlideFrames);
}

void AudioMixer::ApplySettings(Voice& voice, const VoiceSettings& requested, std::uint32_t glideFrames)
{
    const VoiceSettings settings = FiniteSettings(requested);
    // Standing still, it would hold one sample for as long as it does.
    const bool moves = settings.Pitch > 0.0f;
    const float gain = moves ? settings.Gain : 0.0f;
    const SideGains sides = SpreadGain(gain, settings.Pan, IsMono(voice.Source));
    voice.GainLeft.SetTarget(sides.Left, glideFrames);
    voice.GainRight.SetTarget(sides.Right, glideFrames);
    voice.RoomShare.SetTarget(moves ? std::clamp(settings.RoomShare, 0.0f, kHighestGain) : 0.0f, glideFrames);
    const std::uint32_t rate = std::visit([](const auto& reader) { return reader.SampleRate(); }, voice.Source);
    voice.Step = static_cast<double>(std::clamp(settings.Pitch, 0.0f, kHighestPitch)) * rate / kSampleRate;
    voice.FilterCoefficient.SetTarget(FilterCoefficientFor(std::min(settings.LowPassHz, kUnfilteredHz)), glideFrames);
    if (settings.LowPassHz < kUnfilteredHz && !voice.Filtered)
    {
        voice.Filtered = true;
        voice.FilterLeft.Settle(voice.LastRead.Left);
        voice.FilterRight.Settle(voice.LastRead.Right);
    }
}

void AudioMixer::SetPaused(std::uint32_t voice, bool paused)
{
    if (!IsSounding(voice) || Voices[voice].Phase == VoicePhase::Stopping)
        return;
    Voices[voice].Phase = paused ? VoicePhase::Paused : VoicePhase::Playing;
    Voices[voice].Fade.SetTarget(paused ? 0.0f : 1.0f, kFadeFrames);
}

void AudioMixer::LetGo(std::uint32_t voice)
{
    if (!IsSounding(voice) || Voices[voice].WasLetGo)
        return;
    Voice& ending = Voices[voice];
    ending.WasLetGo = true;
    if (ending.EndClip == nullptr)
    {
        Stop(voice);
        return;
    }
    const ClipReader leaving = std::get<ClipReader>(ending.Source); // only clips have an end
    if (leaving.IsInEndClip())
        return;
    ending.Leaving = leaving;
    ending.Source = ClipReader({ .Body = ending.EndClip });
    ending.EndClipShare = LinearRamp(0.0f);
    ending.EndClipShare.SetTarget(1.0f, kFadeFrames);
}

void AudioMixer::Stop(std::uint32_t voice)
{
    if (!IsSounding(voice))
        return;
    Voices[voice].Phase = VoicePhase::Stopping;
    Voices[voice].Fade.SetTarget(0.0f, kFadeFrames);
}

bool AudioMixer::IsSounding(std::uint32_t voice) const
{
    return voice < Voices.size() && Voices[voice].Phase != VoicePhase::Free;
}

void AudioMixer::Render(std::span<float> stereo)
{
    for (std::size_t from = 0; from < stereo.size(); from += kPartFrames * 2)
        RenderPart(stereo.subspan(from, std::min(kPartFrames * 2, stereo.size() - from)));
}

void AudioMixer::RenderPart(std::span<float> stereo)
{
    const std::span<float> sent = std::span(SentToRoom).first(stereo.size() / 2);
    std::ranges::fill(stereo, 0.0f);
    std::ranges::fill(sent, 0.0f);
    for (Voice& voice : Voices)
        if (voice.Phase != VoicePhase::Free)
            MixVoice(voice, stereo);
    Room.AddTo(stereo, sent);
    Limiter.Process(stereo);
}

void AudioMixer::MixVoice(Voice& voice, std::span<float> stereo)
{
    StreamReader* const stream = std::get_if<StreamReader>(&voice.Source);
    if (stream != nullptr)
        stream->BeginBlock(stereo.size() / 2, voice.Step);
    for (std::size_t at = 0; at + 1 < stereo.size() && !IsOver(voice) && !IsFadedOut(voice); at += 2)
    {
        if (IsSilent(voice))
        {
            PassSilently(voice, (stereo.size() - at) / 2);
            break;
        }
        const StereoSample sample = ReadFiltered(voice);
        const float fade = voice.Fade.Take();
        stereo[at] += sample.Left * voice.GainLeft.Take() * fade;
        stereo[at + 1] += sample.Right * voice.GainRight.Take() * fade;
        SentToRoom[at / 2] += (sample.Left + sample.Right) * 0.5f * voice.RoomShare.Take() * fade;
    }
    if (stream != nullptr)
        stream->EndBlock();
    if (IsOver(voice) || (voice.Phase == VoicePhase::Stopping && IsFadedOut(voice)))
        voice.Phase = VoicePhase::Free;
}

StereoSample AudioMixer::ReadSource(Voice& voice)
{
    const StereoSample sample = std::visit([&](auto& reader) { return reader.Take(voice.Step); }, voice.Source);
    if (voice.EndClipShare.IsSettled())
        return sample;
    const StereoSample leaving = voice.Leaving.Take(voice.Step);
    const float share = voice.EndClipShare.Take();
    return { .Left = std::lerp(leaving.Left, sample.Left, share), .Right = std::lerp(leaving.Right, sample.Right, share) };
}

StereoSample AudioMixer::ReadFiltered(Voice& voice)
{
    voice.LastRead = ReadSource(voice);
    if (!voice.Filtered)
        return voice.LastRead;
    const float coefficient = voice.FilterCoefficient.Take();
    StereoSample filtered;
    filtered.Left = voice.FilterLeft.Process(voice.LastRead.Left, coefficient);
    filtered.Right =
        IsMono(voice.Source) ? filtered.Left : voice.FilterRight.Process(voice.LastRead.Right, coefficient);
    return filtered;
}

void AudioMixer::PassSilently(Voice& voice, std::size_t frames)
{
    voice.Fade.Finish();
    voice.EndClipShare.Finish();
    if (voice.Phase == VoicePhase::Playing)
        std::visit([&](auto& reader) { reader.Skip(voice.Step * static_cast<double>(frames)); }, voice.Source);
}

bool AudioMixer::IsSilent(const Voice& voice)
{
    return voice.GainLeft.IsSettledAtZero() && voice.GainRight.IsSettledAtZero()
        && voice.RoomShare.IsSettledAtZero();
}

// An end clip shorter than its fade waits for what it interrupted to fade.
bool AudioMixer::IsOver(const Voice& voice)
{
    return IsAtEnd(voice.Source) && voice.EndClipShare.IsSettled();
}

bool AudioMixer::IsFadedOut(const Voice& voice)
{
    return voice.Phase != VoicePhase::Playing && voice.Fade.IsSettled();
}
