#include "AbilityPass.h"

#include <authored/AuthoredValueTraits.h>
#include <attributes/AttributeSet.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <controller/Aim.h>
#include <gameplay_tags/EntityMatch.h>
#include <abilities/AbilityGrantEntries.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <time/ActorTimeSystem.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    bool Compare(double left, AbilityCompare compare, double right)
    {
        switch (compare)
        {
        case AbilityCompare::AtLeast: return left >= right;
        case AbilityCompare::AtMost: return left <= right;
        case AbilityCompare::Above: return left > right;
        case AbilityCompare::Below: return left < right;
        case AbilityCompare::Equals: return left == right;
        case AbilityCompare::NotEquals: return left != right;
        }
        return false;
    }

    AuthoredValue NumberAs(double number, DataFieldKind kind)
    {
        switch (kind)
        {
        case DataFieldKind::Int: return AuthoredValue::Int(std::llround(number));
        case DataFieldKind::Bool: return AuthoredValue::Bool(number != 0.0);
        default: return AuthoredValue::Float(number);
        }
    }

    AuthoredValue VectorOf(const Vec3d& vector)
    {
        return AuthoredValueTraits<Vec3d>::Encode(vector);
    }
}

std::uint64_t AbilityPass::ClockOf(const AbilityActor& actor, AbilityTimeDomain domain) const
{
    const World& world = Entities;
    if (domain == AbilityTimeDomain::Actor && world.IsRegistered<ActorTime>())
        if (const ActorTime* time = world.TryGet<ActorTime>(actor.Entity))
            return ActorTicks(*time);
    return Now.TickIndex;
}

std::uint64_t AbilityPass::PhaseTicks(const AbilityActor& actor, const AbilityRecord& record,
                                      const AbilityDefinition& definition) const
{
    const std::uint64_t now = ClockOf(actor, definition.Phases[record.Phase].Domain);
    return now > record.PhaseStart ? now - record.PhaseStart : 0;
}

const AbilityParameterValue* AbilityPass::ParameterOf(const AbilityActor& actor, std::size_t slot,
                                                      std::uint8_t parameter) const
{
    const AbilityGrant* grant = GrantOf(actor, slot);
    const AbilityGrantEntries* entries = std::as_const(Entities).TryGetResource<AbilityGrantEntries>();
    if (grant == nullptr || entries == nullptr)
        return nullptr;
    const std::span<const AbilityParameterValue> supplied = entries->Parameters(grant->Entry);
    return parameter < supplied.size() ? &supplied[parameter] : nullptr;
}

// An unset or unknown tag parameter asks nothing of the actor.
bool AbilityPass::TagsHold(const AbilityActor& actor, std::size_t slot, const AbilityCondition& condition) const
{
    static const GameplayTagContainer kNoTags{};
    const GameplayTagContainer* held = actor.Tags();
    const GameplayTagContainer& tags = held != nullptr ? *held : kNoTags;
    if (TagRegistry == nullptr || !condition.Tags.Matches(tags, *TagRegistry))
        return false;
    const auto carries = [&](std::uint8_t parameter, bool wanted) {
        const AbilityParameterValue* value = ParameterOf(actor, slot, parameter);
        return value == nullptr || !value->Tag.IsValid() || tags.HasDescendantOf(*TagRegistry, value->Tag) == wanted;
    };
    return std::ranges::all_of(condition.ParameterAll, [&](std::uint8_t parameter) { return carries(parameter, true); })
        && std::ranges::all_of(condition.ParameterNone, [&](std::uint8_t parameter) { return carries(parameter, false); });
}

const AbilityGrant* AbilityPass::GrantOf(const AbilityActor& actor, std::size_t slot) const
{
    if (slot >= kAbilitySlotCapacity)
        return Admitting.Id.IsValid() ? &Admitting : nullptr;
    return actor.Grant(actor.Record(slot).Grant);
}

EntityId AbilityPass::EntityOf(const AbilityActor& actor, std::size_t slot, const AbilityValue& value) const
{
    if (value.Source == AbilityValueSource::Port)
    {
        switch (value.Port)
        {
        case AbilityPort::Actor: return actor.Entity;
        case AbilityPort::Instigator:
            return slot < kAbilitySlotCapacity ? actor.Record(slot).Instigator : actor.Entity;
        case AbilityPort::Target: return Target;
        case AbilityPort::Source:
        {
            const AbilityGrant* grant = GrantOf(actor, slot);
            return grant != nullptr ? ResolvePersistableRef(Entities, grant->Source) : EntityId{};
        }
        default: return EntityId{};
        }
    }
    if (value.Source == AbilityValueSource::Local && slot < kAbilitySlotCapacity && value.Local != kAbilityNoLocal)
    {
        const AbilityLocalValue& local = actor.Locals(slot).Values[value.Local];
        if (local.Set && (value.Field != AbilityHitField::Entity || local.Hit))
            return local.Entity;
    }
    EntityId constant;
    if (value.Source == AbilityValueSource::Constant && value.Constant.TryGetEntity(constant))
        return constant;
    return EntityId{};
}

double AbilityPass::Number(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                           const AbilityValue& value)
{
    switch (value.Source)
    {
    case AbilityValueSource::Constant:
    {
        double number = 0.0;
        std::int64_t whole = 0;
        bool truth = false;
        if (value.Constant.TryGetFloat(number))
            return number;
        if (value.Constant.TryGetInt(whole))
            return static_cast<double>(whole);
        return value.Constant.TryGetBool(truth) && truth ? 1.0 : 0.0;
    }
    case AbilityValueSource::Local:
        return slot < kAbilitySlotCapacity && value.Local != kAbilityNoLocal
            ? actor.Locals(slot).Values[value.Local].Number
            : 0.0;
    case AbilityValueSource::Parameter:
    {
        if (value.Parameter >= definition.Parameters.size())
            return 0.0;
        const AbilityParameterValue* supplied = ParameterOf(actor, slot, value.Parameter);
        return supplied != nullptr ? supplied->Number : definition.Parameters[value.Parameter].Default;
    }
    case AbilityValueSource::Port:
    {
        if (slot >= kAbilitySlotCapacity)
            return 0.0;
        const AbilityRecord& record = actor.Record(slot);
        switch (value.Port)
        {
        case AbilityPort::PhaseTicks: return static_cast<double>(PhaseTicks(actor, record, definition));
        case AbilityPort::Pulse: return static_cast<double>(record.Pulse);
        case AbilityPort::PhaseProgress:
        {
            const std::uint32_t full = definition.Phases[record.Phase].ProgressTicks;
            return full == 0 ? 0.0
                             : std::min(1.0, static_cast<double>(PhaseTicks(actor, record, definition)) / full);
        }
        case AbilityPort::TimeScale: return ActorScaleNow(Entities, actor.Entity);
        default: return 0.0;
        }
    }
    }
    return 0.0;
}

void AbilityPass::Evaluate(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                           const AbilityValue& value, AuthoredValue& out)
{
    if (value.Source == AbilityValueSource::Constant)
    {
        out = value.Constant;
        return;
    }
    if (value.Source == AbilityValueSource::Parameter)
    {
        out = ParameterValue(actor, slot, definition, value);
        return;
    }
    if (value.Source == AbilityValueSource::Port)
    {
        switch (value.Port)
        {
        case AbilityPort::Actor:
        case AbilityPort::Instigator:
        case AbilityPort::Target:
        case AbilityPort::Source: out = AuthoredValue::Entity(EntityOf(actor, slot, value)); return;
        case AbilityPort::AimOrigin: out = VectorOf(AimOf(Entities, actor.Entity).Origin); return;
        case AbilityPort::AimDirection: out = VectorOf(AimOf(Entities, actor.Entity).Direction); return;
        default: out = NumberAs(Number(actor, slot, definition, value), value.As); return;
        }
    }
    out = LocalValue(actor, slot, definition, value);
}

AuthoredValue AbilityPass::ParameterValue(const AbilityActor& actor, std::size_t slot,
                                          const AbilityDefinition& definition, const AbilityValue& value) const
{
    if (value.Parameter >= definition.Parameters.size())
        return AuthoredValue{};
    const AuthoredParameter& declared = definition.Parameters[value.Parameter];
    const AbilityParameterValue* supplied = ParameterOf(actor, slot, value.Parameter);
    switch (declared.Type)
    {
    case AuthoredParameterType::Number: return NumberAs(supplied != nullptr ? supplied->Number : declared.Default, value.As);
    case AuthoredParameterType::String:
        return AuthoredValue::String(supplied != nullptr ? supplied->Text : declared.DefaultText);
    case AuthoredParameterType::Tag: return AuthoredValue::Tag(supplied != nullptr ? supplied->Tag : GameplayTagId{});
    }
    return AuthoredValue{};
}

AuthoredValue AbilityPass::LocalValue(const AbilityActor& actor, std::size_t slot,
                                      const AbilityDefinition& definition, const AbilityValue& value)
{
    if (slot >= kAbilitySlotCapacity || value.Local == kAbilityNoLocal)
        return AuthoredValue{};
    const AbilityLocalValue& local = actor.Locals(slot).Values[value.Local];
    switch (definition.Locals[value.Local].Type)
    {
    case AbilityLocalType::Bool: return AuthoredValue::Bool(local.Number != 0.0);
    case AbilityLocalType::Int:
    case AbilityLocalType::Float: return NumberAs(local.Number, value.As);
    case AbilityLocalType::Vec3: return VectorOf(local.Point);
    case AbilityLocalType::Entity: return AuthoredValue::Entity(local.Entity);
    case AbilityLocalType::Hit:
        return value.Field == AbilityHitField::Entity ? AuthoredValue::Entity(local.Entity)
            : value.Field == AbilityHitField::Normal  ? VectorOf(local.Normal)
                                                      : VectorOf(local.Point);
    case AbilityLocalType::Entities: return AuthoredValue{};
    }
    return AuthoredValue{};
}

bool AbilityPass::AllHold(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                          const std::vector<std::uint16_t>& conditions, std::uint16_t& failing)
{
    for (const std::uint16_t condition : conditions)
    {
        if (!Holds(actor, slot, definition, condition))
        {
            failing = condition;
            return false;
        }
    }
    return true;
}

bool AbilityPass::Holds(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                        std::uint16_t index)
{
    const AbilityCondition& condition = definition.Conditions[index];
    const World& world = Entities;
    switch (condition.Kind)
    {
    case AbilityConditionKind::Tags: return TagsHold(actor, slot, condition);
    case AbilityConditionKind::Attribute:
    {
        const AttributeSet* set = world.IsRegistered<AttributeSet>() ? world.TryGet<AttributeSet>(actor.Entity) : nullptr;
        if (set == nullptr || !set->Has(condition.Attribute))
            return false;
        return Compare(set->GetCurrent(condition.Attribute), condition.Compare,
                       Number(actor, slot, definition, condition.Value));
    }
    case AbilityConditionKind::Local:
        return slot < kAbilitySlotCapacity && actor.Locals(slot).Values[condition.Subject.Local].Set
            && Compare(actor.Locals(slot).Values[condition.Subject.Local].Number, condition.Compare,
                       Number(actor, slot, definition, condition.Value));
    case AbilityConditionKind::Hit:
    {
        if (slot >= kAbilitySlotCapacity)
            return false;
        const AbilityLocalValue& hit = actor.Locals(slot).Values[condition.Subject.Local];
        return hit.Set && hit.Hit;
    }
    case AbilityConditionKind::TargetLost:
    {
        if (slot >= kAbilitySlotCapacity)
            return false;
        const AbilityLocalValue& held = actor.Locals(slot).Values[condition.Subject.Local];
        return held.Set && held.Entity.IsValid() && !world.IsAlive(held.Entity);
    }
    case AbilityConditionKind::Entity:
    {
        return EntityMatches(world, EntityOf(actor, slot, condition.Subject), condition.Components,
                             condition.HasTags ? &condition.Tags : nullptr, TagRegistry);
    }
    case AbilityConditionKind::PhaseTicks:
        return slot < kAbilitySlotCapacity
            && Compare(static_cast<double>(PhaseTicks(actor, actor.Record(slot), definition)), condition.Compare,
                       Number(actor, slot, definition, condition.Value));
    case AbilityConditionKind::Pulse:
        return slot < kAbilitySlotCapacity
            && Compare(static_cast<double>(actor.Record(slot).Pulse), condition.Compare,
                       Number(actor, slot, definition, condition.Value));
    case AbilityConditionKind::Input:
    {
        const std::uint8_t action = slot < kAbilitySlotCapacity ? actor.Record(slot).TriggerAction : kAbilityNoTrigger;
        const bool held = action != kAbilityNoTrigger && action < actor.Input.Values.size()
            && actor.Input.Values[action].IsHeld();
        return held == condition.Held;
    }
    case AbilityConditionKind::Query:
    {
        if (Host.Queries == nullptr)
            return false;
        Inputs.resize(condition.Arguments.size());
        for (std::size_t i = 0; i < condition.Arguments.size(); ++i)
            Evaluate(actor, slot, definition, condition.Arguments[i], Inputs[i]);
        bool truth = false;
        return Host.Queries->Evaluate(condition.Query, Inputs, Answer) == AuthoredQueryStatus::Value
            && Answer.TryGetBool(truth) && truth;
    }
    case AbilityConditionKind::All:
        return std::ranges::all_of(condition.Children,
                                   [&](std::uint16_t child) { return Holds(actor, slot, definition, child); });
    case AbilityConditionKind::Any:
        return std::ranges::any_of(condition.Children,
                                   [&](std::uint16_t child) { return Holds(actor, slot, definition, child); });
    case AbilityConditionKind::Not:
        return !condition.Children.empty() && !Holds(actor, slot, definition, condition.Children.front());
    }
    return false;
}
