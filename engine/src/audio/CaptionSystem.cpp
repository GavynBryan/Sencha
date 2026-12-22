#include <audio/CaptionSystem.h>

#include <app/GameContexts.h>
#include <audio/AudioCaptionComponent.h>
#include <audio/AudioService.h>
#include <audio/AudioSourceComponent.h>
#include <audio/AudioSourceRuntime.h>
#include <audio/CaptionRuntime.h>
#include <audio/SoundPlayer.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>

namespace
{
CaptionPayload MakePayload(const AudioCaptionComponent& caption)
{
    return CaptionPayload{
        .Kind = caption.Kind,
        .Channel = caption.Channel,
        .Priority = caption.Priority,
        .Text = caption.Text,
        .Speaker = caption.Speaker,
        .DurationSeconds = caption.DurationSeconds,
        .MergeDuplicates = caption.MergeDuplicates,
    };
}

float LongestSeconds(const SoundPlayer* sounds, DataAssetHandle sound)
{
    return sounds != nullptr ? sounds->LongestSeconds(sound) : 0.0f;
}

void CaptionPlayback(CaptionRuntime& captions, const SoundPlayer* sounds, bool noAudio, const World& world,
                     EntityId entity, const AudioSourceComponent& source, AudioCaptionComponent& caption)
{
    const auto begin = [&] {
        caption.Caption = captions.BeginVoiceCaption(source.Voice, MakePayload(caption), CaptionSource{ entity },
                                                     LongestSeconds(sounds, source.Sound));
        caption.CaptionAttempted = true;
    };
    if (source.Voice.IsValid())
    {
        // Captioned while it could be heard, whatever the volume is set to.
        if (sounds != nullptr && !sounds->IsInReach(source.Voice))
        {
            if (source.Voice == caption.CaptionedVoice && sounds->IsPlaying(source.Voice))
            {
                captions.ReleaseCaption(caption.Caption, source.Voice);
                caption.CaptionedVoice = {};
            }
            return;
        }
        if (source.Voice == caption.CaptionedVoice)
            return;
        begin();
        caption.CaptionedVoice = source.Voice;
        return;
    }
    const bool playbackFailed = source.PlayOnActive && (source.Started || noAudio);
    if (!playbackFailed || caption.CaptionAttempted)
        return;
    caption.CaptionAttempted = true;
    if (sounds == nullptr || !sounds->WouldBeOutOfReach(world, source.Sound, { .Target = entity }))
        begin();
}
} // namespace

void CaptionSystem::Audio(AudioContext& ctx)
{
    // Captions are read by a person, so they age on the wall clock. This phase
    // runs once per rendered frame; charging it a fixed tick's worth each time
    // made subtitles expire faster the higher the frame rate, and kept them
    // ageing on frames that simulated nothing.
    Update(
        Captions,
        (AudioBackend != nullptr && AudioBackend->IsValid())
            ? AudioBackend
            : nullptr,
        ctx.Entities,
        ctx.Partitions,
        static_cast<float>(ctx.WallDeltaSeconds));
}

void CaptionSystem::Update(
    CaptionRuntime* captions,
    const AudioService* audio,
    World& world,
    const StoragePartitionSet& partitions,
    float dtSeconds)
{
    if (captions == nullptr)
        return;

    if (world.IsRegistered<AudioCaptionComponent>())
    {
        const AudioSourceRuntime* runtime =
            world.TryGetResource<AudioSourceRuntime>();
        const SoundPlayer* sounds =
            runtime != nullptr ? runtime->Sounds : nullptr;
        const bool hasSources =
            world.IsRegistered<AudioSourceComponent>();
        const bool noAudio = audio == nullptr;

        Query<Write<AudioCaptionComponent>> query(world);
        query.ForEachChunkIn(partitions, [&](auto& view)
        {
            auto captionComponents =
                view.template Write<AudioCaptionComponent>();
            for (std::uint32_t i = 0; i < view.Count(); ++i)
            {
                const EntityId entity = view.Entity(i);
                AudioCaptionComponent& caption =
                    captionComponents[i];
                const AudioSourceComponent* source = hasSources
                    ? world.TryGet<AudioSourceComponent>(entity)
                    : nullptr;

                if (source == nullptr)
                {
                    if (!caption.WarnedOrphan)
                    {
                        caption.WarnedOrphan = true;
                        captions->ContentLog().Warn(
                            "CaptionSystem: AudioCaptionComponent without an "
                            "AudioSourceComponent sibling is inert");
                    }
                    continue;
                }

                CaptionPlayback(*captions, sounds, noAudio, world, entity, *source, caption);
            }
        });
    }

    captions->Tick(audio, dtSeconds);
}
