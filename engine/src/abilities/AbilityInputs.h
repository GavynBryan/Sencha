#pragma once

#include "AbilityActor.h"

#include <abilities/AbilityDefinition.h>
#include <abilities/AbilitySystem.h>
#include <authored/AuthoredEvaluator.h>
#include <time/FrameClock.h>

#include <cstddef>
#include <cstdint>
#include <optional>

struct AbilityParameterValue;

// Fixed ticks the record's phase has run, on the clock the phase counts by.
[[nodiscard]] std::uint64_t AbilityPhaseTicks(const AbilityActor& actor, const AbilityRecord& record,
                                              const AbilityDefinition& definition, const FixedSimTime& now);
// `domain`'s clock for the actor, in ticks.
[[nodiscard]] std::uint64_t AbilityClock(const AbilityActor& actor, AbilityTimeDomain domain, const FixedSimTime& now);

// What an ability's values read for one record. While a grant is admitted there
// is no record: `slot` is past the last, `admitting` is the grant, and locals are
// unset.
class AbilityInputs final : public AuthoredInputs
{
public:
    AbilityInputs(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                  const FixedSimTime& now, const AbilityGrant& admitting, EntityId target,
                  const AbilityHeldPointFn& findHeldPoint);

    [[nodiscard]] AuthoredReading Find(std::uint16_t input, AuthoredValue& scratch) const override;

    // Where a shot of the actor's sets out, found once however many values read it.
    [[nodiscard]] const AbilityHeldPoint& AimStart() const;
    // Which way something falls that is let go of at the place `place` reads. None where it was not found with the place.
    [[nodiscard]] std::optional<GravityFrame> GravityFrameOfPlace(const CompiledAuthoredValue& place) const;

private:
    [[nodiscard]] AuthoredValue PortValue(const AbilityInput& input) const;
    [[nodiscard]] AuthoredValue LocalValue(const AbilityInput& input) const;
    [[nodiscard]] AuthoredValue HitFieldValue(const AbilityLocalValue& hit, AbilityHitField field) const;
    [[nodiscard]] AuthoredValue ParameterValue(const AbilityInput& input) const;
    [[nodiscard]] AuthoredReading LocalIfSet(const AbilityInput& input, AuthoredValue& scratch) const;
    [[nodiscard]] AuthoredReading Attribute(const AbilityInput& input, AuthoredValue& scratch) const;
    [[nodiscard]] bool TriggerHeld() const;
    // Both zero while a grant is admitted.
    [[nodiscard]] double PhaseTicks() const;
    [[nodiscard]] double PhaseProgress() const;
    // What the grant came from.
    [[nodiscard]] EntityId Source() const;

    // Null while a grant is admitted.
    [[nodiscard]] const AbilityRecord* Record() const;
    [[nodiscard]] const AbilityGrant* Grant() const;
    [[nodiscard]] const AbilityLocalValue& Local(const AbilityInput& input) const;
    // What the grant gives the parameter; null when it gives none.
    [[nodiscard]] const AbilityParameterValue* Supplied(const AbilityInput& input) const;

    const AbilityActor& Actor;
    std::size_t Slot;
    const AbilityDefinition& Definition;
    const FixedSimTime& Now;
    const AbilityGrant& Admitting;
    EntityId Target;
    const AbilityHeldPointFn& FindHeldPoint;
    mutable std::optional<AbilityHeldPoint> FoundAimStart;
};
