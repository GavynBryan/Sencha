#pragma once

#include <abilities/AbilityBindingNames.h>

#include <array>

// The persisted names of an ability's choices: the ports a value reads, the types a local holds, the fields of a
// hit, the kinds of op besides a lease, and when a cost is paid.
inline constexpr std::array<AbilityNamed<AbilityPort>, 11> kAbilityPortNames{ {
    { "actor", AbilityPort::Actor },
    { "instigator", AbilityPort::Instigator },
    { "aim.origin", AbilityPort::AimOrigin },
    { "aim.start", AbilityPort::AimStart },
    { "aim.direction", AbilityPort::AimDirection },
    { "phase.progress", AbilityPort::PhaseProgress },
    { "phase.ticks", AbilityPort::PhaseTicks },
    { "pulse", AbilityPort::Pulse },
    { "time.scale", AbilityPort::TimeScale },
    { "target", AbilityPort::Target },
    { "source", AbilityPort::Source },
} };

inline constexpr std::array<AbilityNamed<AbilityLocalType>, 7> kAbilityLocalTypeNames{ {
    { "bool", AbilityLocalType::Bool },
    { "int", AbilityLocalType::Int },
    { "float", AbilityLocalType::Float },
    { "vec3", AbilityLocalType::Vec3 },
    { "entity", AbilityLocalType::Entity },
    { "hit", AbilityLocalType::Hit },
    { "entities", AbilityLocalType::Entities },
} };

inline constexpr std::array<AbilityNamed<AbilityHitField>, 4> kAbilityHitFieldNames{ {
    { "entity", AbilityHitField::Entity },
    { "point", AbilityHitField::Point },
    { "normal", AbilityHitField::Normal },
    { "up", AbilityHitField::Up },
} };

inline constexpr std::array<AbilityNamed<AbilityOpKind>, 5> kAbilityOpKindNames{ {
    { "invoke", AbilityOpKind::Invoke },
    { "query", AbilityOpKind::Query },
    { "set", AbilityOpKind::Set },
    { "commit", AbilityOpKind::Commit },
    { "cue", AbilityOpKind::Cue },
} };

inline constexpr std::array<AbilityNamed<AbilityCostTiming>, 2> kAbilityCostTimingNames{ {
    { "start", AbilityCostTiming::Start },
    { "commit", AbilityCostTiming::Commit },
} };

inline constexpr std::array<AbilityNamed<AbilityCostRepeat>, 2> kAbilityCostRepeatNames{ {
    { "once", AbilityCostRepeat::Once },
    { "per_pulse", AbilityCostRepeat::PerPulse },
} };
