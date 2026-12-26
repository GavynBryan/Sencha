#include "AbilityInputs.h"

#include <abilities/AbilityGrantEntries.h>
#include <attributes/AttributeSet.h>
#include <authored/AuthoredValueTraits.h>
#include <controller/Aim.h>
#include <time/ActorTime.h>
#include <time/ActorTimeSystem.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
AuthoredValue NumberAs(double number, DataFieldKind kind)
{
    switch (kind)
    {
    case DataFieldKind::Int: return AuthoredValue::Int(std::llround(number));
    case DataFieldKind::Bool: return AuthoredValue::Bool(number != 0.0);
    default: return AuthoredValue::Float(number);
    }
}

AuthoredReading Built(AuthoredValue value, AuthoredValue& scratch)
{
    if (value.IsNone())
        return AuthoredReading::Nothing();
    scratch = std::move(value);
    return { .Value = &scratch };
}
} // namespace

std::uint64_t AbilityClock(const AbilityActor& actor, AbilityTimeDomain domain, const FixedSimTime& now)
{
    const World& world = *actor.Entities;
    if (domain == AbilityTimeDomain::Actor && world.IsRegistered<ActorTime>())
        if (const ActorTime* time = world.TryGet<ActorTime>(actor.Entity))
            return ActorTicks(*time);
    return now.TickIndex;
}

std::uint64_t AbilityPhaseTicks(const AbilityActor& actor, const AbilityRecord& record,
                                const AbilityDefinition& definition, const FixedSimTime& now)
{
    const std::uint64_t clock = AbilityClock(actor, definition.Phases[record.Phase].Domain, now);
    return clock > record.PhaseStart ? clock - record.PhaseStart : 0;
}

AbilityInputs::AbilityInputs(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                             const FixedSimTime& now, const AbilityGrant& admitting, EntityId target,
                             const AbilityHeldPointFn& findHeldPoint)
    : Actor(actor)
    , Slot(slot)
    , Definition(definition)
    , Now(now)
    , Admitting(admitting)
    , Target(target)
    , FindHeldPoint(findHeldPoint)
{
}

const AbilityRecord* AbilityInputs::Record() const
{
    return Slot < kAbilitySlotCapacity ? &Actor.Record(Slot) : nullptr;
}

const AbilityGrant* AbilityInputs::Grant() const
{
    if (const AbilityRecord* record = Record())
        return Actor.Grant(record->Grant);
    return Admitting.Id.IsValid() ? &Admitting : nullptr;
}

const AbilityLocalValue& AbilityInputs::Local(const AbilityInput& input) const
{
    static const AbilityLocalValue kUnset{};
    return Slot < kAbilitySlotCapacity && input.Local != kAbilityNoLocal ? Actor.Locals(Slot).Values[input.Local]
                                                                        : kUnset;
}

const AbilityParameterValue* AbilityInputs::Supplied(const AbilityInput& input) const
{
    const AbilityGrant* grant = Grant();
    const AbilityGrantEntries* entries = std::as_const(*Actor.Entities).TryGetResource<AbilityGrantEntries>();
    if (grant == nullptr || entries == nullptr)
        return nullptr;
    const std::span<const AbilityParameterValue> supplied = entries->Parameters(grant->Entry);
    return input.Parameter < supplied.size() ? &supplied[input.Parameter] : nullptr;
}

double AbilityInputs::PhaseTicks() const
{
    const AbilityRecord* record = Record();
    return record != nullptr ? static_cast<double>(AbilityPhaseTicks(Actor, *record, Definition, Now)) : 0.0;
}

double AbilityInputs::PhaseProgress() const
{
    const AbilityRecord* record = Record();
    const std::uint32_t full = record != nullptr ? Definition.Phases[record->Phase].ProgressTicks : 0;
    return full == 0 ? 0.0 : std::min(1.0, PhaseTicks() / full);
}

EntityId AbilityInputs::Source() const
{
    const AbilityGrant* grant = Grant();
    return grant != nullptr ? ResolvePersistableRef(*Actor.Entities, grant->Source) : EntityId{};
}

const AbilityHeldPoint& AbilityInputs::AimStart() const
{
    if (!FoundAimStart)
    {
        const World& world = *Actor.Entities;
        const Vec3d origin = AimOf(world, Actor.Entity).Origin;
        FoundAimStart = FindHeldPoint ? FindHeldPoint(world, Actor.Entity, origin)
                                      : AbilityHeldPoint{ origin, GravityFrameOfRoot(world, Actor.Entity) };
    }
    return *FoundAimStart;
}

std::optional<GravityFrame> AbilityInputs::GravityFrameOfPlace(const CompiledAuthoredValue& place) const
{
    if (place.Source != AuthoredValueSource::Input || place.Input >= Definition.Inputs.size())
        return std::nullopt;
    const AbilityInput& input = Definition.Inputs[place.Input];
    if (input.Kind == AbilityInputKind::Local)
        return Local(input).GravityFrame;
    if (input.Kind == AbilityInputKind::Port && input.Port == AbilityPort::AimStart)
        return AimStart().GravityFrame;
    return std::nullopt;
}

AuthoredValue AbilityInputs::HitFieldValue(const AbilityLocalValue& hit, AbilityHitField field) const
{
    switch (field)
    {
    case AbilityHitField::Entity: return AuthoredValue::Entity(hit.Entity);
    case AbilityHitField::Normal: return AuthoredValueTraits<Vec3d>::Encode(hit.Normal);
    case AbilityHitField::Up:
    {
        const World& world = *Actor.Entities;
        const GravityFrame falls = hit.GravityFrame ? *hit.GravityFrame : GravityFrameOfRoot(world, Actor.Entity);
        return AuthoredValueTraits<Vec3d>::Encode(UpOf(falls));
    }
    case AbilityHitField::Point:
    case AbilityHitField::None: break;
    }
    return AuthoredValueTraits<Vec3d>::Encode(hit.Point);
}

AuthoredValue AbilityInputs::PortValue(const AbilityInput& input) const
{
    const World& world = *Actor.Entities;
    const AbilityRecord* record = Record();
    const auto ofActivation = [&](double number) {
        return record != nullptr ? NumberAs(number, input.As) : AuthoredValue{};
    };
    switch (input.Port)
    {
    case AbilityPort::Actor: return AuthoredValue::Entity(Actor.Entity);
    case AbilityPort::Instigator: return AuthoredValue::Entity(record != nullptr ? record->Instigator : Actor.Entity);
    case AbilityPort::Target: return AuthoredValue::Entity(Target);
    case AbilityPort::Source: return AuthoredValue::Entity(Source());
    case AbilityPort::AimOrigin: return AuthoredValueTraits<Vec3d>::Encode(AimOf(world, Actor.Entity).Origin);
    case AbilityPort::AimStart: return AuthoredValueTraits<Vec3d>::Encode(AimStart().Point);
    case AbilityPort::AimDirection: return AuthoredValueTraits<Vec3d>::Encode(AimOf(world, Actor.Entity).Direction);
    case AbilityPort::TimeScale: return NumberAs(ActorScaleNow(world, Actor.Entity), input.As);
    case AbilityPort::PhaseTicks: return ofActivation(PhaseTicks());
    case AbilityPort::Pulse: return ofActivation(record != nullptr ? static_cast<double>(record->Pulse) : 0.0);
    case AbilityPort::PhaseProgress: return ofActivation(PhaseProgress());
    }
    return AuthoredValue{};
}

AuthoredValue AbilityInputs::LocalValue(const AbilityInput& input) const
{
    if (Record() == nullptr || input.Local >= Definition.Locals.size())
        return AuthoredValue{};
    const AbilityLocalValue& local = Local(input);
    switch (Definition.Locals[input.Local].Type)
    {
    case AbilityLocalType::Bool: return AuthoredValue::Bool(local.Number != 0.0);
    case AbilityLocalType::Int:
    case AbilityLocalType::Float: return NumberAs(local.Number, input.As);
    case AbilityLocalType::Vec3: return AuthoredValueTraits<Vec3d>::Encode(local.Point);
    case AbilityLocalType::Entity: return AuthoredValue::Entity(local.Entity);
    case AbilityLocalType::Hit: return HitFieldValue(local, input.Field);
    case AbilityLocalType::Entities: break;
    }
    return AuthoredValue{};
}

AuthoredValue AbilityInputs::ParameterValue(const AbilityInput& input) const
{
    if (input.Parameter >= Definition.Parameters.size())
        return AuthoredValue{};
    const AuthoredParameter& declared = Definition.Parameters[input.Parameter];
    const AbilityParameterValue* supplied = Supplied(input);
    switch (declared.Type)
    {
    case AuthoredParameterType::Number:
        return NumberAs(supplied != nullptr ? supplied->Number : declared.Default, input.As);
    case AuthoredParameterType::String:
        return AuthoredValue::String(supplied != nullptr ? supplied->Text : declared.DefaultText);
    case AuthoredParameterType::Tag: return AuthoredValue::Tag(supplied != nullptr ? supplied->Tag : GameplayTagId{});
    }
    return AuthoredValue{};
}

AuthoredReading AbilityInputs::LocalIfSet(const AbilityInput& input, AuthoredValue& scratch) const
{
    const AbilityLocalValue& local = Local(input);
    if (!local.Set || (input.Field != AbilityHitField::None && !local.Hit))
        return AuthoredReading::Nothing();
    return Built(LocalValue(input), scratch);
}

AuthoredReading AbilityInputs::Attribute(const AbilityInput& input, AuthoredValue& scratch) const
{
    const AttributeSet* set = std::as_const(*Actor.Entities).TryGetIfRegistered<AttributeSet>(Actor.Entity);
    if (set == nullptr || !set->Has(input.Attribute))
        return AuthoredReading::Nothing();
    return Built(AuthoredValue::Float(set->GetCurrent(input.Attribute)), scratch);
}

bool AbilityInputs::TriggerHeld() const
{
    const AbilityRecord* record = Record();
    const std::uint8_t action = record != nullptr ? record->TriggerAction : kAbilityNoTrigger;
    return action != kAbilityNoTrigger && action < Actor.Input.Values.size() && Actor.Input.Values[action].IsHeld();
}

AuthoredReading AbilityInputs::Find(std::uint16_t index, AuthoredValue& scratch) const
{
    if (index >= Definition.Inputs.size())
        return AuthoredReading::Nothing();
    const AbilityInput& input = Definition.Inputs[index];
    switch (input.Kind)
    {
    case AbilityInputKind::Port: return Built(PortValue(input), scratch);
    case AbilityInputKind::Parameter: return Built(ParameterValue(input), scratch);
    case AbilityInputKind::Local: return Built(LocalValue(input), scratch);
    case AbilityInputKind::LocalIfSet: return LocalIfSet(input, scratch);
    case AbilityInputKind::Attribute: return Attribute(input, scratch);
    case AbilityInputKind::Struck: return Built(AuthoredValue::Bool(Local(input).Set && Local(input).Hit), scratch);
    case AbilityInputKind::TargetLost:
        return Built(AuthoredValue::Bool(Local(input).Set && Local(input).Entity.IsValid()
                                         && !Actor.Entities->IsAlive(Local(input).Entity)),
                     scratch);
    case AbilityInputKind::TriggerHeld: return Built(AuthoredValue::Bool(TriggerHeld()), scratch);
    }
    return AuthoredReading::Nothing();
}
