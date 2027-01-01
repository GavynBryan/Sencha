#pragma once

#include <cstddef>

// Starting points measured against the first content, not product limits. Every
// one is part of a component layout or a compiled table, so changing one is an ABI
// change; the compiler reports content that exceeds one as `capacity`.

// Grants one actor holds; its owner is sent a list of the same most (AbilityGrantsWire.h).
inline constexpr std::size_t kAbilityGrantCapacity = 64;
inline constexpr std::size_t kAbilityLiveRecordCapacity = 4;
inline constexpr std::size_t kAbilityLingeringRecordCapacity = 2;
// The authority's records: the slots every machine is sent.
inline constexpr std::size_t kAbilityRecordCapacity = kAbilityLiveRecordCapacity + kAbilityLingeringRecordCapacity;
// A predicting client's guesses, in slots after the authority's: one for every
// activation the authority can hold live, so a client can guess whatever it admits.
inline constexpr std::size_t kAbilityGuessCapacity = kAbilityLiveRecordCapacity;
inline constexpr std::size_t kAbilitySlotCapacity = kAbilityRecordCapacity + kAbilityGuessCapacity;

// Slots, not locals: a hit or an entity list takes two.
inline constexpr std::size_t kAbilityLocalSlotCapacity = 8;
inline constexpr std::size_t kAbilityLocalCapacity = kAbilityLocalSlotCapacity;
inline constexpr std::size_t kAbilityEntityListCapacity = 8;

inline constexpr std::size_t kAbilityParameterCapacity = 8;
inline constexpr std::size_t kAbilityPhaseCapacity = 16;
// Cue ops in one phase's pulse, each with a place of its own in every record and on the wire. A shot has a muzzle, a
// breech, a path and an impact, and all that is shown at one place is one cue, however much presents it.
inline constexpr std::size_t kAbilityPulseCueCapacity = 4;
inline constexpr std::size_t kAbilityCostGroupCapacity = 8;
inline constexpr std::size_t kAbilityOwnedTagCapacity = 4;
inline constexpr std::size_t kAbilityConditionDepth = 3;
// Requests waiting on a sleeping actor; they are the only ones a pass carries over.
inline constexpr std::size_t kAbilityDormantRequestCapacity = 32;

// Discrete cues an actor keeps until the oldest is overwritten: a peer misses one
// only if this many newer ones are made before a snapshot carrying it arrives.
// Room for one at each entity of a full list, beside as many others.
inline constexpr std::size_t kAbilityCueLogCapacity = 2 * kAbilityEntityListCapacity;
// Guesses a predicting client remembers having shown, to not show the authority's word for them again: eight full lists.
inline constexpr std::size_t kAbilityGuessedCueMemory = 8 * kAbilityEntityListCapacity;
