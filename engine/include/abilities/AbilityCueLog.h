#pragma once

#include <abilities/AbilityCapacity.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <world/GravityFrame.h>

#include <cstdint>
#include <type_traits>

class World;

// One discrete cue an ability made: where, at what, and by which activation and
// op, for whatever presents it (docs/gameplay/abilitykit.md, "Presentation").
struct AbilityCueEntry
{
    // Serial order on this actor; zero is an empty entry.
    std::uint16_t Seq = 0;
    GameplayTagId Cue;
    // The activation's identity (AbilityActivationIdentity) and the op that made it.
    std::uint64_t Activation = 0;
    std::uint16_t Op = 0;
    std::uint64_t Tick = 0;
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Zero();
    EntityId Target;
    // The target's NetEntityId, or zero where it has none and in an entry no ability made (AppendSourcedCue). A guess and
    // the authority's entry for it are matched by this one, since by the time the entry arrives the target may have ended.
    std::uint64_t TargetName = 0;
    // Which of the op's cues at this target this tick it is, from zero, counted by
    // the pass that made it rather than by what the ring still holds.
    std::uint8_t Ordinal = 0;
    // Of whatever made the cue, as it was then. Sent, so what presents the cue falls by it on every machine.
    ::GravityFrame GravityFrame{};
};

// The actor's recent discrete cues, newest overwriting oldest. A pulse's cues are not here, but for those given at each
// of a list: the activation's record carries them (AbilityRecord::PulseCues).
struct SENCHA_COMPONENT("sencha.ability_cue_log") AbilityCueLog
{
    AbilityCueEntry Entries[kAbilityCueLogCapacity] = {};
    std::uint16_t NextSeq = 1;
    // How many entries the ring has overwritten.
    std::uint32_t Overwritten = 0;
};

static_assert(std::is_trivially_copyable_v<AbilityCueLog>);
static_assert(0x10000 % kAbilityCueLogCapacity == 0, "NextSeq picks the slot, and wraps.");
static_assert(0x10000 % kAbilityGuessedCueMemory == 0, "AbilityPredictedCues::NextShown picks the slot, and wraps.");

// The discrete cues this machine's guesses made, never sent: a guess written into
// the authority's serial stream would hide the authority's entries.
struct SENCHA_COMPONENT("sencha.ability_predicted_cues") AbilityPredictedCues
{
    AbilityCueLog Log;
    // The last serial presented, and the occurrences (AbilityCueOccurrence) whose authority entries are not presented
    // again, newest overwriting oldest.
    std::uint16_t Seen = 0;
    std::uint16_t NextShown = 0;
    std::uint64_t Shown[kAbilityGuessedCueMemory] = {};
};

// Appends `entry` under the next serial number, which it returns. The entry's gravity frame is made from `gravityFrame`, of
// what made the cue, and asserted not to be set already.
std::uint16_t AppendAbilityCue(AbilityCueLog& log, const GravityFrame& gravityFrame, AbilityCueEntry entry);

// Appends to `instigator`'s log, if it keeps one, a cue `source` made outside any
// ability. Its activation is drawn from `family`, the source and the tick, which
// no ability activation shares.
void AppendSourcedCue(World& world, EntityId instigator, std::uint16_t family, EntityId source,
                      const GravityFrame& gravityFrame, AbilityCueEntry entry);

// One occurrence as every machine names it: the activation, op, tick, target's name
// and ordinal, which a guess and the authority's entry for it share.
[[nodiscard]] std::uint64_t AbilityCueOccurrence(const AbilityCueEntry& entry);

// The serial last appended, or zero.
[[nodiscard]] constexpr std::uint16_t NewestAbilityCue(const AbilityCueLog& log)
{
    return static_cast<std::uint16_t>(log.NextSeq - 1);
}

#if !defined(SENCHA_CODEGEN)
#  include <abilities/AbilityCueLog.sencha.h>
#  include <abilities/AbilityCueLogWire.h>
#endif
