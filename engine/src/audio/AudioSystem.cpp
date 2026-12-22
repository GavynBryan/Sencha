#include <audio/AudioSystem.h>

#include <app/GameContexts.h>
#include <audio/AudioService.h>
#include <audio/AudioSourceComponent.h>
#include <audio/AudioSourceRuntime.h>
#include <audio/MixFader.h>
#include <audio/MixState.h>
#include <audio/MusicSourceComponent.h>
#include <audio/SoundPlayer.h>
#include <camera/PresentedFrame.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <presentation/DataAssetHolds.h>

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace
{
// Starts or lets go of what the source asks for. True when it is left playing.
bool SyncSourceVoice(SoundPlayer& sounds, const World& world, EntityId entity, AudioSourceComponent& source)
{
    const bool live = sounds.IsPlaying(source.Voice);
    if (!source.PlayOnActive)
    {
        if (live)
        {
            sounds.LetGo(source.Voice);
            source.Voice = {};
        }
        return false;
    }
    if (live)
        return true;
    if (!source.Looping && source.Started)
        return false;

    source.Voice = {};
    if (!source.Sound.IsValid())
        return false;
    source.Voice = sounds.Play(
        world, source.Sound, { .Gain = source.Gain, .Looping = source.Looping, .Target = entity });
    source.Started = true;
    return source.Voice.IsValid();
}

AudioSourceRuntime RuntimeOf(const World& world)
{
    const AudioSourceRuntime* runtime = world.TryGetResource<AudioSourceRuntime>();
    return runtime != nullptr ? *runtime : AudioSourceRuntime{};
}
} // namespace

void AudioSystem::Audio(AudioContext& ctx)
{
    Update(AudioBackend, ctx.Entities, ctx.Partitions, ctx.Presentation.Alpha, ctx.WallDeltaSeconds);
}

void AudioSystem::Update(
    AudioService* audio,
    World& world,
    const StoragePartitionSet& partitions,
    double presentationAlpha,
    double wallSeconds)
{
    if (audio == nullptr || !audio->IsValid())
        return;

    const AudioSourceRuntime runtime = RuntimeOf(world);
    // Before Tick, which is what sends the levels they set to the mixer.
    UpdatePlayers(runtime, world, partitions, presentationAlpha, wallSeconds);
    audio->Tick();
    if (runtime.Sounds != nullptr)
        SyncSources(*runtime.Sounds, world, partitions);
}

void AudioSystem::UpdatePlayers(const AudioSourceRuntime& runtime, World& world, const StoragePartitionSet& partitions,
                                double presentationAlpha, double wallSeconds)
{
    if (runtime.Sounds != nullptr)
    {
        // What is heard agrees with what is drawn, through a link included.
        const PresentedFrame* frame = TryPresentedFrame(world);
        runtime.Sounds->Update(world, frame != nullptr && frame->Valid ? &frame->View.Pose : nullptr, presentationAlpha,
                               wallSeconds);
    }
    if (runtime.Mix != nullptr)
        FadeMix(*runtime.Mix, runtime.Sounds, world, wallSeconds);
    if (runtime.Music != nullptr)
        PlayMusic(*runtime.Music, world, partitions, wallSeconds);
}

void AudioSystem::SyncSources(SoundPlayer& sounds, World& world, const StoragePartitionSet& partitions)
{
    SilenceDormant(sounds, partitions);
    if (!world.IsRegistered<AudioSourceComponent>())
        return;

    for (StoragePartitionId partition : partitions.Members())
        PlayingByPartition[partition.Value].clear();

    Query<Write<AudioSourceComponent>> query(world);
    query.ForEachChunkIn(partitions, [&](auto& view)
    {
        std::vector<VoiceId>& playing =
            PlayingByPartition[view.Partition().Value];
        auto sources = view.template Write<AudioSourceComponent>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            if (SyncSourceVoice(sounds, world, view.Entity(i), sources[i]))
                playing.push_back(sources[i].Voice);
    });
}

void AudioSystem::FadeMix(MixFader& mix, const SoundPlayer* sounds, const World& world, double wallSeconds)
{
    HeldMixStates.clear();
    ForEachDataAssetHeld<MixState>(world, [&](DataAssetHandle state, const std::vector<DataAssetHold>&) {
        HeldMixStates.push_back(state);
    });
    if (sounds != nullptr)
        sounds->AppendMixStates(HeldMixStates);
    mix.Update(HeldMixStates, wallSeconds);
}

void AudioSystem::PlayMusic(MusicPlayer& music, World& world, const StoragePartitionSet& partitions, double wallSeconds)
{
    WantedMusic.clear();
    ForEachDataAssetHeld<MusicTrack>(world, [&](DataAssetHandle track, const std::vector<DataAssetHold>& holds) {
        WantedMusic.push_back({ .Track = track, .Priority = std::ranges::max(holds, {}, &DataAssetHold::Order).Order });
    });
    if (world.IsRegistered<MusicSourceComponent>())
    {
        Query<Read<MusicSourceComponent>> query(world);
        query.ForEachChunkIn(partitions, [&](auto& view) {
            for (const MusicSourceComponent& source : view.template Read<MusicSourceComponent>())
                WantedMusic.push_back({ .Track = source.Track, .Priority = source.Priority });
        });
    }
    music.Update(WantedMusic, wallSeconds);
}

void AudioSystem::SilenceDormant(SoundPlayer& sounds, const StoragePartitionSet& partitions)
{
    std::unordered_set<std::uint16_t> active;
    active.reserve(partitions.Size());
    for (StoragePartitionId partition : partitions.Members())
        active.insert(partition.Value);

    std::erase_if(PlayingByPartition, [&](const auto& entry)
    {
        if (active.contains(entry.first))
            return false;
        for (VoiceId voice : entry.second)
            sounds.Stop(voice);
        return true;
    });
}
