#pragma once

#include <assets/data/DataAssetHandle.h>
#include <audio/AudioService.h>
#include <audio/AudioVoice.h>
#include <audio/SoundPlayer.h>
#include <ecs/World.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstddef>
#include <span>
#include <vector>

class EditorDocument;
struct SelectableRef;

struct AuditionedSound
{
    DataAssetHandle Sound;
    float Gain = 1.0f;
    bool Looping = false;
    Vec3d Position;
};

// What each selected object with an AudioSource plays, from where it is.
[[nodiscard]] std::vector<AuditionedSound> SoundsOf(const EditorDocument& level, std::span<const SelectableRef> selected);

// Plays sounds of a level for its author as the game would: with its buses, through the same player and mixer.
// `acoustics` is what PublishedAcoustics::WorldToAsk gives, null while there are none. Owner thread.
class SoundAudition
{
public:
    SoundAudition(LoggingProvider& logging, const EngineAudioConfig& gameAudio, const AudioClipCache& clips,
                  const DataAssetCache& definitions);

    // Whether there is a device to hear anything on.
    [[nodiscard]] bool CanPlay() const { return Player.CanPlay(); }
    // Stops what is playing and starts these. How many started, by the rules of SoundPlayer::Play.
    std::size_t Play(std::span<const AuditionedSound> sounds, const World* acoustics, const Transform3f& ears);
    void Stop();
    [[nodiscard]] bool IsPlaying() const;
    // Once a frame, playing or not, so that what was stopped is let go.
    void Update(const World* acoustics, const Transform3f& ears, double seconds);

    [[nodiscard]] const AudioService& Mixer() const { return Audio; }
    [[nodiscard]] std::span<const VoiceId> StartedVoices() const { return Voices; }

private:
    [[nodiscard]] const World& WorldOf(const World* acoustics) const { return acoustics != nullptr ? *acoustics : NoAcoustics; }

    AudioService Audio;
    SoundPlayer Player;
    const World NoAcoustics;
    std::vector<VoiceId> Voices;
};
