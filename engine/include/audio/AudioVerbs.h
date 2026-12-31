#pragma once

#include <audio/AudioVoice.h>
#include <audio/MixState.h>
#include <audio/MusicTrack.h>
#include <audio/SoundDefinition.h>
#include <audio/SoundPlayer.h>
#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <math/Vec.h>
#include <presentation/PresentationOwner.h>

#include <optional>
#include <utility>
#include <vector>

class World;
struct AudioSourceRuntime;

// The audio operations' provider, over the World's AudioSourceRuntime. All are
// cosmetic: a presentation runs them, and nothing in the simulation reads them.
class AudioOperations
{
public:
    explicit AudioOperations(World& world);
    ~AudioOperations();

    AudioOperations(const AudioOperations&) = delete;
    AudioOperations& operator=(const AudioOperations&) = delete;

    SENCHA_VERB("audio.play")
    SENCHA_LABEL("Play sound")
    SENCHA_PHRASE("Play {sound}[ at {target}][ at {point}][ of {of}]")
    SENCHA_CATEGORY("Audio")
    SENCHA_DESCRIPTION("Plays a sound once.")
    SENCHA_COSMETIC
    VerbAdmission Play(SENCHA_ARG("sound") SENCHA_LABEL("Sound") SENCHA_DESCRIPTION("The sound to play.")
                           SENCHA_DATA_ASSET(kSoundDefinitionType) AuthoredDataRef sound,
                       SENCHA_ARG("target") SENCHA_LABEL("Target")
                           SENCHA_DESCRIPTION("The entity it comes from, and follows.") SENCHA_OMIT_UNREPLICATED
                               std::optional<EntityId> target = std::nullopt,
                       SENCHA_ARG("point") SENCHA_LABEL("Point")
                           SENCHA_DESCRIPTION("Where it comes from, in world space, when it follows nothing.")
                               std::optional<Vec3d> point = std::nullopt,
                       SENCHA_ARG("gain") SENCHA_LABEL("Gain") SENCHA_DESCRIPTION("Multiplies the sound's own gain.")
                           SENCHA_RANGE(0, 1) float gain = 1.0f,
                       SENCHA_ARG("of") SENCHA_LABEL("Of")
                           SENCHA_DESCRIPTION("Whose attribute its pitch follows, when its sound says it follows one. "
                                              "The target when not given.") SENCHA_OMIT_UNREPLICATED
                               std::optional<EntityId> of = std::nullopt);

    SENCHA_LEASE("audio.loop")
    SENCHA_LABEL("Loop sound")
    SENCHA_PHRASE("Loop {sound}[ at {target}][ at {point}][ of {of}]")
    SENCHA_CATEGORY("Audio")
    SENCHA_DESCRIPTION("Plays a sound on a loop while held, then its end clip.")
    SENCHA_COSMETIC
    VerbAdmission Loop(const VerbInvocation& invocation,
                       SENCHA_ARG("sound") SENCHA_LABEL("Sound") SENCHA_DESCRIPTION("The sound to play.")
                           SENCHA_DATA_ASSET(kSoundDefinitionType) AuthoredDataRef sound,
                       SENCHA_TARGET("target") SENCHA_LABEL("Target")
                           SENCHA_DESCRIPTION("The entity it comes from, and follows.")
                               std::optional<EntityId> target = std::nullopt,
                       SENCHA_ARG("point") SENCHA_LABEL("Point")
                           SENCHA_DESCRIPTION("Where it comes from, in world space, when it follows nothing.")
                               std::optional<Vec3d> point = std::nullopt,
                       SENCHA_ARG("gain") SENCHA_LABEL("Gain") SENCHA_DESCRIPTION("Multiplies the sound's own gain.")
                           SENCHA_RANGE(0, 1) float gain = 1.0f,
                       SENCHA_ARG("of") SENCHA_LABEL("Of")
                           SENCHA_DESCRIPTION("Whose attribute its pitch follows, when its sound says it follows one. "
                                              "The target when not given.") SENCHA_OMIT_UNREPLICATED
                               std::optional<EntityId> of = std::nullopt);
    SENCHA_LEASE_RELEASE("audio.loop")
    VerbAdmission EndLoop(const VerbInvocation& invocation);

    SENCHA_LEASE("audio.mix")
    SENCHA_LABEL("Change mix")
    SENCHA_PHRASE("Keep the mix at {state}")
    SENCHA_CATEGORY("Audio")
    SENCHA_DESCRIPTION("Puts a mix state in force while held, then fades it out.")
    SENCHA_COSMETIC
    VerbAdmission HoldMix(const VerbInvocation& invocation,
                          SENCHA_ARG("state") SENCHA_LABEL("State") SENCHA_DESCRIPTION("The change to make.")
                              SENCHA_DATA_ASSET(kMixStateType) AuthoredDataRef state);
    SENCHA_LEASE_RELEASE("audio.mix")
    VerbAdmission EndMix(const VerbInvocation& invocation);

    SENCHA_LEASE("audio.music")
    SENCHA_LABEL("Play music")
    SENCHA_PHRASE("Keep the music at {track}")
    SENCHA_CATEGORY("Audio")
    SENCHA_DESCRIPTION("Wants a track while held. The most important that is wanted plays.")
    SENCHA_COSMETIC
    VerbAdmission HoldMusic(const VerbInvocation& invocation,
                            SENCHA_ARG("track") SENCHA_LABEL("Track") SENCHA_DESCRIPTION("The track to play.")
                                SENCHA_DATA_ASSET(kMusicTrackType) AuthoredDataRef track,
                            SENCHA_ARG("priority") SENCHA_LABEL("Priority")
                                SENCHA_DESCRIPTION("The highest wins. A place's own music is 0 unless it says otherwise.")
                                    int priority = 1);
    SENCHA_LEASE_RELEASE("audio.music")
    VerbAdmission EndMusic(const VerbInvocation& invocation);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    [[nodiscard]] SoundPlayer* Sounds() const;
    // Null where nothing can be heard.
    [[nodiscard]] const AudioSourceRuntime* Heard() const;
    VoiceId Start(AuthoredDataRef sound, const SoundStart& start, VerbAdmission& admission);
    void LetGoOfLoop(const LeaseOwner& owner);

    World* Entities;
    PresentationWriterId WriterId;
    std::vector<std::pair<LeaseOwner, VoiceId>> Loops;
};

#if !defined(SENCHA_CODEGEN)
#  include <audio/AudioVerbs.sencha.h>
#endif
