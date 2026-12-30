#include <audio/AudioService.h>

#include "AudioDevice.h"
#include "BusLevels.h"
#include "VoiceScheduler.h"
#include "mix/ThreadedMixer.h"

#include <core/handle/HandlePool.h>
#include <core/logging/RepeatedFailureLog.h>
#include <core/text/Slug.h>
#include <math/FiniteOr.h>

#include <algorithm>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    // About a second. The number of sounds can cross the limit many times in one fight.
    constexpr std::uint32_t kFramesToEndCrowding = 60;

    struct PlayingSound
    {
        std::uint32_t MixerVoice = 0;
        std::uint32_t Bus = 0;
        VoiceSettings Asked;
        std::uint8_t Priority = 0;
        bool HasEndClip = false;
        bool Paused = false;
        bool Heard = false;
        std::uint64_t StartOrder = 0;
    };

    std::optional<std::uint32_t> IndexOf(std::span<const AudioBus> buses, std::string_view name)
    {
        const auto found = std::ranges::find(buses, name, &AudioBus::Name);
        if (found == buses.end())
            return std::nullopt;
        return static_cast<std::uint32_t>(found - buses.begin());
    }

    std::vector<AudioBus> BusesFrom(const EngineAudioConfig& config, Logger& log)
    {
        std::vector<AudioBus> buses{ { .Name = "Engine", .MaxVoices = 1 } };
        for (const EngineAudioBusConfig& bus : config.Buses)
        {
            if (bus.Name.empty() || bus.MaxVoices == 0)
                log.Error("skipping a bus with no name or no voices");
            else if (IndexOf(buses, bus.Name))
                log.Error("duplicate bus name '{}', skipping", bus.Name);
            else
            {
                const std::optional<std::uint32_t> parent = IndexOf(buses, bus.Parent);
                const bool isSecondRoom = bus.Rings && std::ranges::any_of(buses, &AudioBus::Rings);
                if (isSecondRoom)
                    log.Error("bus '{}' does not ring: another already does, and there is one room", bus.Name);
                if (!parent && !bus.Parent.empty())
                    log.Error("bus '{}' is under none: its parent '{}' is not listed before it", bus.Name, bus.Parent);
                buses.push_back({ .Name = bus.Name,
                                  .MaxVoices = bus.MaxVoices,
                                  .Volume = bus.Volume,
                                  .Muted = bus.Muted,
                                  .StealPolicy = bus.StealPolicy,
                                  .Parent = parent,
                                  .LowPassHz = bus.LowPassHz,
                                  .Rings = bus.Rings && !isSecondRoom,
                                  .SliderLabel = bus.SliderLabel });
            }
        }
        return buses;
    }

    // The bus's name in lower case, with '_' for whatever a setting's name may not have.
    std::string SettingNameOf(std::string_view bus)
    {
        std::string name = SlugOf(bus);
        std::ranges::replace(name, '-', '_');
        return name;
    }

    std::vector<BusSlider> SlidersFor(std::span<const AudioBus> buses, Logger& log)
    {
        std::vector<BusSlider> sliders;
        for (const AudioBus& bus : buses)
        {
            if (bus.SliderLabel.empty())
                continue;
            std::string setting = SettingNameOf(bus.Name);
            if (setting.empty() || std::ranges::find(sliders, setting, &BusSlider::Setting) != sliders.end())
                log.Error("bus '{}' gets no slider: its name has no letter or digit, or is too like another's", bus.Name);
            else
                sliders.push_back({ .Bus = bus.Name, .Label = bus.SliderLabel, .Setting = std::move(setting) });
        }
        return sliders;
    }

    // Every bus full, and as many again fading out after being replaced.
    std::uint32_t MixerVoicesFor(std::span<const AudioBus> buses)
    {
        std::uint32_t voices = 0;
        for (const AudioBus& bus : buses)
            voices += 2u * bus.MaxVoices;
        return voices;
    }
}

struct AudioService::State
{
    State(Logger& log, std::vector<AudioBus> buses, bool enablePlayback)
        : Log(log)
        , Buses(std::move(buses))
        , Sliders(SlidersFor(Buses, log))
        , Mixer(MixerVoicesFor(Buses))
    {
        UpdateMix(); // so there is a level for every bus from the start
        if (enablePlayback)
            Device.emplace(log, Mixer);
    }

    [[nodiscard]] std::optional<std::uint32_t> FindBus(std::string_view name) const { return IndexOf(Buses, name); }

    // At pitch 0 the mixer keeps it silent, so it must not take the place of one that is heard.
    [[nodiscard]] static bool StandsStill(const PlayingSound& sound)
    {
        return sound.Paused || !(sound.Asked.Pitch > 0.0f);
    }

    [[nodiscard]] float GainIfHeard(const PlayingSound& sound) const
    {
        return StandsStill(sound) ? 0.0f : FiniteOr(sound.Asked.Gain * Levels[sound.Bus].Gain, 0.0f);
    }

    [[nodiscard]] float RoomShareIfHeard(const PlayingSound& sound) const
    {
        return StandsStill(sound) ? 0.0f : FiniteOr(sound.Asked.RoomShare * Levels[sound.Bus].RoomShare, 0.0f);
    }

    // A sound too quiet to hear by itself can still be heard ringing.
    [[nodiscard]] float LoudnessOf(const PlayingSound& sound) const
    {
        return std::max(GainIfHeard(sound), RoomShareIfHeard(sound) * RoomLoudness());
    }

    [[nodiscard]] float RoomLoudness() const
    {
        const BusLevel* ringing = RingingLevel();
        return ringing != nullptr ? ringing->Gain * RoomStrength * std::max(Room.RingLevel, Room.EchoLevel) : 0.0f;
    }

    // Of the bus that rings; null when none does.
    [[nodiscard]] const BusLevel* RingingLevel() const
    {
        const auto ringing = std::ranges::find(Buses, true, &AudioBus::Rings);
        return ringing != Buses.end() ? &Levels[static_cast<std::size_t>(ringing - Buses.begin())] : nullptr;
    }

    [[nodiscard]] VoiceSettings SettingsFor(const PlayingSound& sound) const
    {
        return { .Gain = sound.Heard ? GainIfHeard(sound) : 0.0f,
                 .Pan = sound.Asked.Pan,
                 .Pitch = sound.Asked.Pitch * Levels[sound.Bus].Pitch,
                 .LowPassHz = std::min(sound.Asked.LowPassHz, Levels[sound.Bus].LowPassHz),
                 .RoomShare = sound.Heard ? RoomShareIfHeard(sound) : 0.0f };
    }

    // Chooses which sounds are heard, and tells the mixer.
    void UpdateMix()
    {
        ComputeBusLevels(Buses, MuteUnfocused && !WindowFocused ? 0.0f : MasterVolume, Levels);
        Bids.clear();
        Sounds.ForEach([&](VoiceId, const PlayingSound& sound) {
            Bids.push_back({ .Priority = sound.Priority, .Loudness = LoudnessOf(sound), .Heard = sound.Heard });
        });
        if (const BusLevel* ringing = RingingLevel())
            Mixer.SetRoomLevel(ringing->Gain * RoomStrength, ringing->LowPassHz);
        CrowdedOutCount = Scheduler.Choose(Bids);
        auto bid = Bids.cbegin();
        Sounds.ForEach([&](VoiceId, PlayingSound& sound) {
            sound.Heard = (bid++)->Heard;
            Mixer.Set(sound.MixerVoice, SettingsFor(sound));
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

    // Gives back the voices of sounds that have ended.
    void ForgetEnded()
    {
        std::vector<VoiceId> ended;
        Sounds.ForEach([&](VoiceId id, const PlayingSound& sound) {
            if (Mixer.HasEnded(sound.MixerVoice))
                ended.push_back(id);
        });
        for (const VoiceId id : ended)
            Stop(id);
    }

    void SetPaused(VoiceId id, bool paused)
    {
        PlayingSound* sound = Sounds.Find(id);
        if (sound == nullptr)
            return;
        sound->Paused = paused;
        UpdateMix();
        Mixer.SetPaused(sound->MixerVoice, paused);
    }

    // The sound a new one on this bus replaces, an invalid id when there is room, or
    // nullopt when the bus is full and refuses. The oldest of the least important is
    // replaced, a silent one first: never by something less important still, nor one that can
    // be heard by one that cannot.
    [[nodiscard]] std::optional<VoiceId> SoundToReplaceOn(std::uint32_t bus, const PlayParams& starting)
    {
        const float ringsAt = Levels[bus].RoomShare * RoomLoudness();
        const auto asksToBeHeard = [ringsAt](float gain, float roomShare)
        { return gain > 0.0f || roomShare * ringsAt >= kQuietestHeard; };
        const auto worth = [asksToBeHeard](const PlayingSound& sound) {
            return std::tuple(sound.Priority, asksToBeHeard(sound.Asked.Gain, sound.Asked.RoomShare), sound.StartOrder);
        };
        std::uint32_t playing = 0;
        const PlayingSound* least = nullptr;
        VoiceId leastId;
        Sounds.ForEach([&](VoiceId id, const PlayingSound& sound) {
            if (sound.Bus != bus)
                return;
            ++playing;
            if (least == nullptr || worth(sound) < worth(*least))
            {
                least = &sound;
                leastId = id;
            }
        });
        if (playing < Buses[bus].MaxVoices)
            return VoiceId{};
        if (Buses[bus].StealPolicy != VoiceStealPolicy::StealOldest || least->Priority > starting.Priority)
            return std::nullopt;
        if (asksToBeHeard(least->Asked.Gain, least->Asked.RoomShare) && !asksToBeHeard(starting.Gain, starting.RoomShare))
            return std::nullopt;
        return leastId;
    }

    // Each bus has voices of its own, so a burst on one never silences another.
    [[nodiscard]] VoiceRange VoicesOf(std::uint32_t bus) const
    {
        return { .First = MixerVoicesFor(std::span(Buses).first(bus)),
                 .Count = MixerVoicesFor(std::span(Buses).subspan(bus, 1)) };
    }

    // A voice for a new sound, in place of another when the bus says so. Invalid when there is none.
    // The caller starts it in the mixer at once, at its own level: gliding up to it would soften every shot.
    [[nodiscard]] VoiceId TakeVoice(const PlayParams& params)
    {
        const std::optional<std::uint32_t> bus = FindBus(params.Bus);
        if (!bus)
        {
            if (UnknownBuses.Record())
                Log.Error("a sound does not play: there is no bus '{}'", params.Bus);
            return {};
        }
        ForgetEnded();
        const PlayingSound* replaces = Sounds.Find(params.Replaces);
        const std::optional<VoiceId> replaced = replaces != nullptr && replaces->Bus == *bus
            ? params.Replaces
            : SoundToReplaceOn(*bus, params);
        if (!replaced)
            return {};

        const std::optional<std::uint32_t> voice = Mixer.FindFreeVoice(VoicesOf(*bus));
        if (!voice)
        {
            if (OutOfVoices.Record())
                Log.Warn("sounds are being dropped: bus '{}' stopped and started too many at once", params.Bus);
            return {};
        }
        // Only now: had there been no voice, the old sound would have played on.
        Stop(*replaced);
        Stop(params.Replaces);
        const VoiceId id = Sounds.Emplace(PlayingSound{ .MixerVoice = *voice,
                                                        .Bus = *bus,
                                                        .Asked = { .Gain = params.Gain,
                                                                   .Pan = params.Pan,
                                                                   .Pitch = params.Pitch,
                                                                   .LowPassHz = params.LowPassHz,
                                                                   .RoomShare = params.RoomShare },
                                                        .Priority = params.Priority,
                                                        .HasEndClip = params.End != nullptr,
                                                        .StartOrder = NextStartOrder++ });
        UpdateMix();
        return id;
    }

    Logger& Log;
    std::vector<AudioBus> Buses;
    std::vector<BusSlider> Sliders;
    HandlePool<VoiceTag, PlayingSound> Sounds;
    std::uint64_t NextStartOrder = 0;
    float MasterVolume = 1.0f;
    bool MuteUnfocused = false;
    bool WindowFocused = true;
    std::vector<BusLevel> Levels; // one per bus
    RoomSound Room;
    float RoomStrength = 1.0f;
    VoiceScheduler Scheduler{ kMostSoundsHeard };
    std::vector<VoiceBid> Bids;
    std::uint32_t CrowdedOutCount = 0;
    RepeatedFailureLog OutOfVoices;
    RepeatedFailureLog BadClips;
    RepeatedFailureLog UnknownBuses;
    RepeatedFailureLog UnknownChangedBuses;
    RepeatedFailureLog Crowding{ kFramesToEndCrowding };
    ThreadedMixer Mixer;
    // Last, so its thread has gone before the mixer it calls.
    std::optional<AudioDevice> Device;
};

AudioService::AudioService(LoggingProvider& logging, const EngineAudioConfig& config)
{
    Logger& log = logging.GetLogger<AudioService>();
    Impl = std::make_unique<State>(log, BusesFrom(config, log), config.EnablePlayback);
    if (!config.EnablePlayback)
        log.Info("playback disabled; no device opened");
    else if (IsValid())
        log.Info("initialized ({} buses)", Impl->Buses.size());
}

AudioService::~AudioService() = default;

bool AudioService::IsValid() const
{
    return Impl->Device.has_value() && Impl->Device->IsOpen();
}

VoiceId AudioService::Play(AudioClipKey clipId, std::shared_ptr<const AudioClip> clip, const PlayParams& params)
{
    if (!IsValid())
        return {};
    SharedSoundClips clips{ .Start = params.Start,
                            .Body = std::move(clip),
                            .End = params.End,
                            .Looping = params.Looping,
                            .LoopBeginsAt = params.LoopBeginsAt };
    if (!clips.View().IsPlayable())
    {
        if (Impl->BadClips.Record())
            Impl->Log.Error("cannot play clip {}: it is empty, has more than two channels, or has a start or end of "
                            "another sample rate or channel count", clipId.Value);
        return {};
    }
    const VoiceId id = Impl->TakeVoice(params);
    if (const PlayingSound* sound = Impl->Sounds.Find(id))
        Impl->Mixer.Start(sound->MixerVoice, std::move(clips), Impl->SettingsFor(*sound));
    return id;
}

VoiceId AudioService::PlayStream(std::shared_ptr<SampleRing> stream, const PlayParams& params)
{
    if (!IsValid())
        return {};
    const VoiceId id = Impl->TakeVoice(params);
    if (const PlayingSound* sound = Impl->Sounds.Find(id))
        Impl->Mixer.Start(sound->MixerVoice, std::move(stream), Impl->SettingsFor(*sound));
    return id;
}

void AudioService::Stop(VoiceId id)
{
    Impl->Stop(id);
}

void AudioService::LetGo(VoiceId id)
{
    const PlayingSound* sound = Impl->Sounds.Find(id);
    if (sound != nullptr && sound->HasEndClip)
        Impl->Mixer.LetGo(sound->MixerVoice);
    else
        Impl->Stop(id);
}

void AudioService::Pause(VoiceId id)
{
    Impl->SetPaused(id, true);
}

void AudioService::Resume(VoiceId id)
{
    Impl->SetPaused(id, false);
}

void AudioService::Set(VoiceId id, const VoiceSettings& settings)
{
    if (PlayingSound* sound = Impl->Sounds.Find(id))
        sound->Asked = settings;
}

bool AudioService::HasBus(std::string_view busName) const
{
    return Impl->FindBus(busName).has_value();
}

bool AudioService::SetBusVolume(std::string_view busName, float volume)
{
    const std::optional<std::uint32_t> bus = Impl->FindBus(busName);
    if (!bus)
        return false;
    Impl->Buses[*bus].Volume = volume;
    Impl->UpdateMix();
    return true;
}

bool AudioService::SetBusMuted(std::string_view busName, bool muted)
{
    const std::optional<std::uint32_t> bus = Impl->FindBus(busName);
    if (!bus)
        return false;
    Impl->Buses[*bus].Muted = muted;
    Impl->UpdateMix();
    return true;
}

float AudioService::GetBusVolume(std::string_view busName) const
{
    const std::optional<std::uint32_t> bus = Impl->FindBus(busName);
    return bus ? Impl->Buses[*bus].Volume : 0.0f;
}

bool AudioService::IsBusMuted(std::string_view busName) const
{
    const std::optional<std::uint32_t> bus = Impl->FindBus(busName);
    return bus && Impl->Buses[*bus].Muted;
}

bool AudioService::SetPlayerVolume(std::string_view busName, float volume)
{
    const std::optional<std::uint32_t> bus = Impl->FindBus(busName);
    if (!bus)
        return false;
    Impl->Buses[*bus].PlayerVolume = volume;
    Impl->UpdateMix();
    return true;
}

void AudioService::SetBusChanges(std::span<const BusChange> changes)
{
    for (AudioBus& bus : Impl->Buses)
    {
        bus.ChangeGain = 1.0f;
        bus.ChangeLowPassHz = kUnfilteredHz;
        bus.ChangePitch = 1.0f;
    }
    for (const BusChange& change : changes)
    {
        const std::optional<std::uint32_t> index = Impl->FindBus(change.Bus);
        if (!index)
        {
            if (Impl->UnknownChangedBuses.Record())
                Impl->Log.Error("a mix state changes bus '{}', which is not there", change.Bus);
            continue;
        }
        AudioBus& bus = Impl->Buses[*index];
        bus.ChangeGain *= change.Gain;
        bus.ChangeLowPassHz = std::min(bus.ChangeLowPassHz, change.LowPassHz);
        bus.ChangePitch *= change.Pitch;
    }
}

float AudioService::GetPlayerVolume(std::string_view busName) const
{
    const std::optional<std::uint32_t> bus = Impl->FindBus(busName);
    return bus ? Impl->Buses[*bus].PlayerVolume : 0.0f;
}

const std::vector<BusSlider>& AudioService::BusSliders() const
{
    return Impl->Sliders;
}

bool AudioService::HasRoom() const
{
    return Impl->RingingLevel() != nullptr;
}

void AudioService::SetRoom(const RoomSound& room)
{
    Impl->Room = room;
    Impl->Mixer.SetRoom(room);
}

const RoomSound& AudioService::GetRoom() const
{
    return Impl->Room;
}

void AudioService::SetRoomStrength(float strength)
{
    Impl->RoomStrength = std::max(FiniteOr(strength, 1.0f), 0.0f);
    Impl->UpdateMix();
}

void AudioService::SetMuteUnfocused(bool mute)
{
    Impl->MuteUnfocused = mute;
    Impl->UpdateMix();
}

void AudioService::SetWindowFocused(bool focused)
{
    Impl->WindowFocused = focused;
    Impl->UpdateMix();
}

void AudioService::SetMasterVolume(float volume)
{
    Impl->MasterVolume = std::max(0.0f, volume);
    Impl->UpdateMix();
}

float AudioService::GetMasterVolume() const
{
    return Impl->MasterVolume;
}

void AudioService::Tick()
{
    Impl->ForgetEnded();
    Impl->UpdateMix();
    Impl->Mixer.ReleaseFinished();
    const RepeatedFailureLog::Report crowding = Impl->Crowding.EndPeriod(Impl->CrowdedOutCount);
    if (crowding.Started)
        Impl->Log.Info("more than {} sounds at once: the least important are silent", kMostSoundsHeard);
    if (crowding.Ended)
        Impl->Log.Info("every sound is heard again: {} were silent at a time, on average, in {} frames",
                       crowding.Ended->Failures / crowding.Ended->Periods, crowding.Ended->Periods);
    if (const auto dropped = Impl->OutOfVoices.EndPeriod())
        Impl->Log.Warn("{} sounds were dropped over {} frames", dropped->Failures, dropped->Periods);
    if (const auto bad = Impl->BadClips.EndPeriod())
        Impl->Log.Error("{} sounds had no clips to play over {} frames", bad->Failures, bad->Periods);
    if (const auto lost = Impl->UnknownBuses.EndPeriod())
        Impl->Log.Error("{} sounds named a bus that is not there over {} frames", lost->Failures, lost->Periods);
    if (const auto lost = Impl->UnknownChangedBuses.EndPeriod())
        Impl->Log.Error("mix states changed buses that are not there {} times over {} frames", lost->Failures, lost->Periods);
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
    const PlayingSound* sound = Impl->Sounds.Find(id);
    if (sound == nullptr)
        return VoiceState::Idle;
    return sound->Paused ? VoiceState::Paused : VoiceState::Playing;
}

bool AudioService::IsHeard(VoiceId id) const
{
    const PlayingSound* sound = Impl->Sounds.Find(id);
    return sound != nullptr && sound->Heard;
}

float AudioService::GetLowPassHz(VoiceId id) const
{
    const PlayingSound* sound = Impl->Sounds.Find(id);
    return sound != nullptr ? Impl->SettingsFor(*sound).LowPassHz : 0.0f;
}
