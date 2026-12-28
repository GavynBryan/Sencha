#pragma once

#include <abilities/AbilityCapacity.h>
#include <ecs/ComponentAnnotations.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

inline constexpr std::size_t kAbilityGuessedCueMemory = 16;

// Of a record, before a phase of it is presented.
inline constexpr std::uint8_t kAbilityNoPhasePresented = 0xFF;

enum class AbilityPresentationFollow : std::uint8_t
{
    // Not yet looked at: what the actor already shows is taken as presented.
    Unseen,
    Following,
};

// What this machine has presented of an actor's abilities. Machine-local: never
// replicated, never journaled; every presenting machine keeps its own.
struct SENCHA_COMPONENT("sencha.ability_presentation_state") AbilityPresentationState
{
    struct Shown
    {
        // The record's identity (AbilityActivationIdentity); zero for an empty slot.
        std::uint64_t Activation = 0;
        // AbilityPulseCues::PhaseChanges, and how often each of its cues had been given, when it was last looked at.
        std::uint16_t PulsePhaseChanges = 0;
        std::uint16_t PulseCuesGiven[kAbilityPulseCueCapacity] = {};
        std::uint8_t PresentedPhase = kAbilityNoPhasePresented;
    };

    Shown Records[kAbilitySlotCapacity] = {};
    // Records that went away, so one the wire brings back is not shown again.
    Shown Departed[kAbilitySlotCapacity] = {};
    std::uint8_t NextDeparted = 0;
    std::uint16_t CueSeen = 0;
    // The owner's guessed cues: the last serial presented, and the occurrences
    // (AbilityCueOccurrence) whose authority entries are not presented again.
    std::uint16_t GuessedCueSeen = 0;
    std::uint8_t NextGuessed = 0;
    std::uint64_t Guessed[kAbilityGuessedCueMemory] = {};
    AbilityPresentationFollow Follow = AbilityPresentationFollow::Unseen;
};

static_assert(std::is_trivially_copyable_v<AbilityPresentationState>);

#if !defined(SENCHA_CODEGEN)
#  include <abilities/AbilityPresentationState.sencha.h>
#endif
