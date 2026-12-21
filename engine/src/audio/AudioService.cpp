#include <audio/AudioService.h>

#include "AudioDevice.h"
#include "mix/ThreadedMixer.h"

#include <core/handle/HandlePool.h>
#include <core/logging/RepeatedFailureLog.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace
{
    struct PlayingSound
    {
        std::uint32_t MixerVoice = 0;
        std::uint32_t Bus = 0;
        float Gain = 1.0f;
        float Pan = 0.0f;
        bool Paused = false;
        std::uint64_t StartOrder = 0;
    };

    std::vector<AudioBus> BusesFrom(const EngineAudioConfig& config, Logger& log)
    {
        std::vector<AudioBus> buses{ { .Name = "Engine", .MaxVoices = 1 } };
        for (const EngineAudioBusConfig& bus : config.Buses)
        {
            if (bus.Name.empty() || bus.MaxVoices == 0)
                log.Error("skipping a bus with no name or no voices");
            else if (std::ranges::find(buses, bus.Name, &AudioBus::Name) != buses.end())
                log.Error("duplicate bus name '{}', skipping", bus.Name);
            else
                buses.push_back({ .Name = bus.Name,
                                  .MaxVoices = bus.MaxVoices,
                                  .Volume = bus.Volume,
                                  .Muted = bus.Muted,
                                  .StealPolicy = bus.StealPolicy });
        }
        return buses;
    }

    // Every bus full, and as many again fading out after being replaced.
    std::uint32_t MixerVoicesFor(const std::vector<AudioBus>& buses)
    {
        std::uint32_t voices = 0;
        for (const AudioBus& bus : buses)
            voices += 2u * bus.MaxVoices;
        return voices;
    }
}

struct AudioService::State
{
    State(Logger& log, std::vector<AudioBus> buses)
        : Log(log)
        , Buses(std::move(buses))
        , Mixer(MixerVoicesFor(Buses))
        , Device(log, Mixer)
    {
    }

    [[nodiscard]] std::optional<std::uint32_t> FindBus(std::string_view name) const
    {
        const auto found = std::ranges::find(Buses, name, &AudioBus::Name);
        if (found == Buses.end())
            return std::nullopt;
        return static_cast<std::uint32_t>(found - Buses.begin());
    }

    [[nodiscard]] VoiceSettings SettingsFor(const PlayingSound& sound, float masterVolume) const
    {
        const AudioBus& bus = Buses[sound.Bus];
        return { .Gain = bus.Muted ? 0.0f : sound.Gain * bus.Volume * masterVolume, .Pan = sound.Pan };
    }

    void RefreshSettings(float masterVolume)
    {
        Sounds.ForEach([&](VoiceId, const PlayingSound& sound) {
            Mixer.Set(sound.MixerVoice, SettingsFor(sound, masterVolume));
        });
    }

    void Stop(VoiceId id)
    {
        if (const PlayingSound* sound = Sounds.Find(id))
        {
            Mixer.Stop(sound->MixerVoice);
            Sounds.Erase(id);
        }
    }

    // False when the bus is full and does not give way.
    bool MakeRoomOn(std::uint32_t bus)
    {
        std::uint32_t playing = 0;
        VoiceId oldest;
        std::uint64_t oldestOrder = 0;
        Sounds.ForEach([&](VoiceId id, const PlayingSound& sound) {
            if (sound.Bus != bus)
                return;
            ++playing;
            if (!oldest.IsValid() || sound.StartOrder < oldestOrder)
            {
                oldest = id;
                oldestOrder = sound.StartOrder;
            }
        });
        if (playing < Buses[bus].MaxVoices)
            return true;
        if (Buses[bus].StealPolicy != VoiceStealPolicy::StealOldest)
            return false;
        Stop(oldest);
        return true;
    }

    Logger& Log;
    std::vector<AudioBus> Buses;
    HandlePool<VoiceTag, PlayingSound> Sounds;
    std::uint64_t Started = 0;
    RepeatedFailureLog OutOfVoices;
    ThreadedMixer Mixer;
    // Last, so its thread has gone before the mixer it calls.
    AudioDevice Device;
};

AudioService::AudioService(LoggingProvider& logging, const EngineAudioConfig& config)
{
    Logger& log = logging.GetLogger<AudioService>();
    if (!config.EnablePlayback)
    {
        log.Info("playback disabled; no device opened");
        return;
    }
    Impl = std::make_unique<State>(log, BusesFrom(config, log));
    if (IsValid())
        log.Info("initialized ({} buses)", Impl->Buses.size());
}

AudioService::~AudioService() = default;

bool AudioService::IsValid() const
{
    return Impl != nullptr && Impl->Device.IsOpen();
}

VoiceId AudioService::Play(AudioClipKey clipId, std::shared_ptr<const AudioClip> clip, const PlayParams& params)
{
    if (!IsValid())
        return {};
    if (clip == nullptr || !ClipReader::IsPlayable(*clip))
    {
        Impl->Log.Error(":Play: clip {} is empty or has more than two channels", clipId.Value);
        return {};
    }
    const std::optional<std::uint32_t> bus = Impl->FindBus(params.Bus);
    if (!bus)
    {
        Impl->Log.Error(":Play: unknown bus '{}'", params.Bus);
        return {};
    }
    if (!Impl->MakeRoomOn(*bus))
        return {};

    PlayingSound sound{ .Bus = *bus, .Gain = params.Gain, .Pan = params.Pan, .StartOrder = Impl->Started++ };
    const std::optional<std::uint32_t> voice =
        Impl->Mixer.Start(std::move(clip), params.Looping, Impl->SettingsFor(sound, MasterVolume));
    if (!voice)
    {
        if (Impl->OutOfVoices.Record())
            Impl->Log.Warn("sounds are being dropped: too many were replaced at once");
        return {};
    }
    sound.MixerVoice = *voice;
    return Impl->Sounds.Emplace(sound);
}

void AudioService::Stop(VoiceId id)
{
    if (IsValid())
        Impl->Stop(id);
}

void AudioService::Pause(VoiceId id)
{
    PlayingSound* sound = IsValid() ? Impl->Sounds.Find(id) : nullptr;
    if (sound == nullptr)
        return;
    sound->Paused = true;
    Impl->Mixer.SetPaused(sound->MixerVoice, true);
}

void AudioService::Resume(VoiceId id)
{
    PlayingSound* sound = IsValid() ? Impl->Sounds.Find(id) : nullptr;
    if (sound == nullptr)
        return;
    sound->Paused = false;
    Impl->Mixer.SetPaused(sound->MixerVoice, false);
}

bool AudioService::SetBusVolume(std::string_view busName, float volume)
{
    const std::optional<std::uint32_t> bus = Impl != nullptr ? Impl->FindBus(busName) : std::nullopt;
    if (!bus)
        return false;
    Impl->Buses[*bus].Volume = volume;
    Impl->RefreshSettings(MasterVolume);
    return true;
}

bool AudioService::SetBusMuted(std::string_view busName, bool muted)
{
    const std::optional<std::uint32_t> bus = Impl != nullptr ? Impl->FindBus(busName) : std::nullopt;
    if (!bus)
        return false;
    Impl->Buses[*bus].Muted = muted;
    Impl->RefreshSettings(MasterVolume);
    return true;
}

float AudioService::GetBusVolume(std::string_view busName) const
{
    const std::optional<std::uint32_t> bus = Impl != nullptr ? Impl->FindBus(busName) : std::nullopt;
    return bus ? Impl->Buses[*bus].Volume : 0.0f;
}

bool AudioService::IsBusMuted(std::string_view busName) const
{
    const std::optional<std::uint32_t> bus = Impl != nullptr ? Impl->FindBus(busName) : std::nullopt;
    return bus && Impl->Buses[*bus].Muted;
}

void AudioService::SetMasterVolume(float volume)
{
    MasterVolume = std::max(0.0f, volume);
    if (Impl != nullptr)
        Impl->RefreshSettings(MasterVolume);
}

void AudioService::Tick()
{
    if (!IsValid())
        return;
    std::vector<VoiceId> ended;
    Impl->Sounds.ForEach([&](VoiceId id, const PlayingSound& sound) {
        if (Impl->Mixer.HasEnded(sound.MixerVoice))
            ended.push_back(id);
    });
    for (const VoiceId id : ended)
        Impl->Stop(id);
    Impl->Mixer.ReleaseFinishedClips();
    if (const auto dropped = Impl->OutOfVoices.EndPeriod())
        Impl->Log.Warn("{} sounds were dropped over {} frames", dropped->Failures, dropped->Periods);
}

bool AudioService::IsPlaying(VoiceId id) const
{
    return GetState(id) == VoiceState::Playing;
}

bool AudioService::IsPaused(VoiceId id) const
{
    return GetState(id) == VoiceState::Paused;
}

VoiceState AudioService::GetState(VoiceId id) const
{
    const PlayingSound* sound = IsValid() ? Impl->Sounds.Find(id) : nullptr;
    if (sound == nullptr)
        return VoiceState::Idle;
    return sound->Paused ? VoiceState::Paused : VoiceState::Playing;
}
