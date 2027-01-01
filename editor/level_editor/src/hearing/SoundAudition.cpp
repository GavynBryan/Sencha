#include "SoundAudition.h"

#include "document/EditorDocument.h"
#include "selection/SelectableRef.h"

#include <audio/AudioSourceComponent.h>
#include <world/registry/Registry.h>

#include <algorithm>

std::vector<AuditionedSound> SoundsOf(const EditorDocument& level, std::span<const SelectableRef> selected)
{
    const World& world = level.GetRegistry().Components;
    std::vector<AuditionedSound> sounds;
    for (const SelectableRef& ref : selected)
    {
        if (!ref.IsEntity())
            continue;
        const AudioSourceComponent* source = world.TryGetIfRegistered<AudioSourceComponent>(ref.Entity);
        const Transform3f* place = level.GetScene().TryGetWorldTransform(ref.Entity);
        if (source != nullptr && source->Sound.IsValid() && place != nullptr)
            sounds.push_back({ .Sound = source->Sound, .Gain = source->Gain, .Looping = source->Looping,
                               .Position = place->Position });
    }
    return sounds;
}

SoundAudition::SoundAudition(LoggingProvider& logging, const EngineAudioConfig& gameAudio, const AudioClipCache& clips,
                             const DataAssetCache& definitions)
    : Audio(logging, gameAudio)
    , Player(logging, Audio, clips, definitions, nullptr)
{
}

std::size_t SoundAudition::Play(std::span<const AuditionedSound> sounds, const World* acoustics, const Transform3f& ears)
{
    Stop();
    Update(acoustics, ears, 0.0); // a sound starts as loud as it is from where the listener is now
    for (const AuditionedSound& sound : sounds)
    {
        const VoiceId voice = Player.Play(WorldOf(acoustics), sound.Sound,
                                          { .Gain = sound.Gain, .Looping = sound.Looping, .Point = sound.Position });
        if (voice.IsValid())
            Voices.push_back(voice);
    }
    return Voices.size();
}

void SoundAudition::Stop()
{
    for (const VoiceId voice : Voices)
        Player.Stop(voice);
    Voices.clear();
}

bool SoundAudition::IsPlaying() const
{
    return std::ranges::any_of(Voices, [this](VoiceId voice) { return Player.IsPlaying(voice); });
}

void SoundAudition::Update(const World* acoustics, const Transform3f& ears, double seconds)
{
    Player.Update(WorldOf(acoustics), &ears, 0.0, seconds);
    Audio.Tick();
}
