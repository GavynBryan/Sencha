#pragma once

#include <assets/data/DataAssetHandle.h>
#include <audio/AudioVoice.h>
#include <audio/MusicPlayer.h>
#include <ecs/StoragePartitionId.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

class AudioService;
class MixFader;
class SoundPlayer;
class StoragePartitionSet;
class World;
struct AudioContext;
struct AudioSourceRuntime;

// Drives AudioSourceComponent playback for the unified runtime World. Voice
// ownership is indexed by storage partition solely so zones leaving the Audio
// domain can be silenced without touching dormant entity rows.
class AudioSystem
{
public:
    explicit AudioSystem(AudioService* audio = nullptr)
        : AudioBackend(audio)
    {
    }

    void Audio(AudioContext& ctx);
    void Update(
        AudioService* audio,
        World& world,
        const StoragePartitionSet& partitions,
        double presentationAlpha = 0.0,
        double wallSeconds = 0.0);

private:
    void UpdatePlayers(const AudioSourceRuntime& runtime, World& world, const StoragePartitionSet& partitions,
                      double presentationAlpha, double wallSeconds);
    void SyncSources(SoundPlayer& sounds, World& world, const StoragePartitionSet& partitions);
    void FadeMix(MixFader& mix, const SoundPlayer* sounds, const World& world, double wallSeconds);
    void PlayMusic(MusicPlayer& music, World& world, const StoragePartitionSet& partitions, double wallSeconds);
    void SilenceDormant(SoundPlayer& sounds, const StoragePartitionSet& partitions);

    AudioService* AudioBackend = nullptr;
    std::unordered_map<std::uint16_t, std::vector<VoiceId>>
        PlayingByPartition;
    std::vector<DataAssetHandle> HeldMixStates;
    std::vector<MusicRequest> WantedMusic;
};
