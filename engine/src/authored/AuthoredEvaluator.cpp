#include <authored/AuthoredEvaluator.h>

#include <authored/AuthoredQueryDispatcher.h>
#include <authored/AuthoredValueTraits.h>
#include <ecs/World.h>
#include <gameplay_tags/EntityMatch.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/transform/TransformComponents.h>

#include <utility>

namespace
{
ConditionAnswer YesIf(bool holds)
{
    return holds ? ConditionAnswer::Yes : ConditionAnswer::No;
}

ConditionAnswer WithoutValue(const AuthoredReading& reading)
{
    return reading.Known ? ConditionAnswer::No : ConditionAnswer::NotKnown;
}

ConditionAnswer Opposite(ConditionAnswer answer)
{
    if (answer == ConditionAnswer::NotKnown)
        return answer;
    return YesIf(answer == ConditionAnswer::No);
}

ConditionAnswer Both(ConditionAnswer left, ConditionAnswer right)
{
    if (left == ConditionAnswer::No || right == ConditionAnswer::No)
        return ConditionAnswer::No;
    return left == ConditionAnswer::Yes ? right : left;
}

AuthoredReading MemberOf(const AuthoredReading& whole, std::int32_t member)
{
    if (whole.Value == nullptr || member < 0)
        return whole;
    const std::span<const AuthoredValue> members = whole.Value->Children();
    if (static_cast<std::size_t>(member) >= members.size())
        return AuthoredReading::Nothing();
    return { .Value = &members[static_cast<std::size_t>(member)] };
}

bool NamesPlacedEntity(const CompiledAuthoredValue& value)
{
    return value.Source == AuthoredValueSource::Constant
        && value.Constant.Kind() == AuthoredValueKind::PersistentEntity;
}

// Whichever entity carries the identity now. One that is not here may only not be loaded.
AuthoredReading PlacedEntity(const AuthoredValue& constant, const World& world, AuthoredValue& scratch)
{
    PersistentEntityId identity;
    const PersistentEntityIndex* index = world.TryGetResource<PersistentEntityIndex>();
    const EntityId entity = index != nullptr && constant.TryGetPersistentEntity(identity)
        ? index->TryResolve(identity)
        : EntityId{};
    if (!entity.IsValid())
        return AuthoredReading::NotKnown();
    scratch = AuthoredValue::Entity(entity);
    return { .Value = &scratch };
}

AuthoredReading TurnIntoWorld(const AuthoredReadContext& context, std::uint16_t frame, AuthoredValue& value)
{
    AuthoredValue scratch;
    const AuthoredReading reading = context.Inputs.Find(frame, scratch);
    if (reading.Value == nullptr)
        return reading;
    EntityId entity;
    Vec3d vector;
    if (!reading.Value->TryGetEntity(entity) || !context.Entities.IsAlive(entity)
        || !AuthoredValueTraits<Vec3d>::Decode(value, vector) || !context.Entities.IsRegistered<WorldTransform>())
        return AuthoredReading::Nothing();
    const WorldTransform* pose = context.Entities.TryGet<WorldTransform>(entity);
    if (pose == nullptr)
        return AuthoredReading::Nothing();
    value = AuthoredValueTraits<Vec3d>::Encode(pose->Value.Rotation.RotateVector(vector));
    return { .Value = &value };
}

bool ScaleBy(float scale, AuthoredValue& value)
{
    double number = 0.0;
    AuthoredVectorValue vector;
    if (value.TryGetFloat(number))
    {
        value = AuthoredValue::Float(number * scale);
        return true;
    }
    if (value.TryGetVector(vector))
    {
        for (std::uint8_t i = 0; i < vector.Length; ++i)
            vector.Components[i] *= scale;
        value = AuthoredValue::Vector(vector);
        return true;
    }
    return false;
}
} // namespace

AuthoredReading AuthoredEvaluator::Ask(const CompiledAuthoredValue& value, const AuthoredReadContext& context,
                                       std::uint32_t depth, AuthoredValue& answer)
{
    if (context.Queries == nullptr || depth >= kAuthoredQueryDepth)
        return AuthoredReading::Nothing();
    // Sized once, so a nested Ask never moves the pack an outer one is filling.
    if (QueryArguments.size() < kAuthoredQueryDepth)
        QueryArguments.resize(kAuthoredQueryDepth);
    std::vector<AuthoredValue>& arguments = QueryArguments[depth];
    arguments.resize(value.Arguments.size());
    for (std::size_t i = 0; i < arguments.size(); ++i)
        if (const AuthoredReading read = ReadInto(value.Arguments[i], context, depth + 1, arguments[i]);
            read.Value == nullptr)
            return read;
    switch (context.Queries->Evaluate(value.Query, arguments, answer))
    {
    case AuthoredQueryStatus::Value: return { .Value = &answer };
    case AuthoredQueryStatus::Unavailable: return AuthoredReading::Nothing();
    default: return AuthoredReading::NotKnown();
    }
}

AuthoredReading AuthoredEvaluator::Find(const CompiledAuthoredValue& value, const AuthoredReadContext& context,
                                        std::uint32_t depth, AuthoredValue& scratch)
{
    AuthoredReading found{ .Value = &value.Constant };
    if (value.Source == AuthoredValueSource::Input)
        found = context.Inputs.Find(value.Input, scratch);
    else if (value.Source == AuthoredValueSource::Query)
        found = Ask(value, context, depth, scratch);
    else if (NamesPlacedEntity(value))
        found = PlacedEntity(value.Constant, context.Entities, scratch);
    found = MemberOf(found, value.Member);
    const bool turned = value.Frame != kNoAuthoredInput;
    if (found.Value == nullptr || (!turned && !value.Scale))
        return found;

    AuthoredValue changed = *found.Value;
    if (turned)
        if (const AuthoredReading world = TurnIntoWorld(context, value.Frame, changed); world.Value == nullptr)
            return world;
    if (value.Scale && !ScaleBy(*value.Scale, changed))
        return AuthoredReading::Nothing();
    scratch = std::move(changed);
    return { .Value = &scratch };
}

AuthoredReading AuthoredEvaluator::ReadInto(const CompiledAuthoredValue& value, const AuthoredReadContext& context,
                                            std::uint32_t depth, AuthoredValue& out)
{
    const AuthoredReading found = Find(value, context, depth, out);
    if (found.Value == nullptr || found.Value == &out)
        return found;
    if (value.Member >= 0)
    {
        // The whole may have been read into `out`: assigning to that would destroy the member first.
        AuthoredValue member = *found.Value;
        out = std::move(member);
    }
    else
        out = *found.Value;
    return { .Value = &out };
}

bool AuthoredEvaluator::Read(const CompiledAuthoredValue& value, const AuthoredReadContext& context, AuthoredValue& out)
{
    if (ReadInto(value, context, 0, out).Value != nullptr)
        return true;
    out = AuthoredValue{};
    return false;
}

ConditionAnswer AuthoredEvaluator::Compared(const CompiledAuthoredCondition& condition,
                                            const AuthoredReadContext& context)
{
    AuthoredValue subjectScratch;
    const AuthoredReading subject = Find(condition.Subject, context, 0, subjectScratch);
    if (subject.Value == nullptr)
        return WithoutValue(subject);
    ConditionAnswer answer = ConditionAnswer::Yes;
    for (const CompiledAuthoredComparison& comparison : condition.Comparisons)
    {
        AuthoredValue scratch;
        const AuthoredReading with = Find(comparison.With, context, 0, scratch);
        // A placed entity that is not here is none of those that are.
        const bool elsewhere = with.Value == nullptr && NamesPlacedEntity(comparison.With);
        if (elsewhere && comparison.Compare == AuthoredCompare::NotEquals)
            continue;
        if (with.Value == nullptr && !with.Known && !elsewhere)
            answer = ConditionAnswer::NotKnown;
        else if (with.Value == nullptr || !AuthoredComparisonHolds(*subject.Value, comparison.Compare, *with.Value))
            return ConditionAnswer::No;
    }
    return answer;
}

ConditionAnswer AuthoredEvaluator::TagValuesFit(std::span<const CompiledAuthoredValue> values, EntityId entity,
                                                bool held, const AuthoredReadContext& context)
{
    ConditionAnswer answer = ConditionAnswer::Yes;
    for (const CompiledAuthoredValue& value : values)
    {
        AuthoredValue scratch;
        const AuthoredReading named = Find(value, context, 0, scratch);
        GameplayTagId tag;
        if (!named.Known)
            answer = ConditionAnswer::NotKnown;
        else if (named.Value != nullptr && named.Value->TryGetTag(tag) && tag.IsValid()
                 && (context.Tags == nullptr || EntityHoldsTag(context.Entities, entity, tag, *context.Tags) != held))
            return ConditionAnswer::No;
    }
    return answer;
}

ConditionAnswer AuthoredEvaluator::EntityFits(const CompiledAuthoredCondition& condition,
                                              const AuthoredReadContext& context)
{
    AuthoredValue scratch;
    const AuthoredReading subject = Find(condition.Subject, context, 0, scratch);
    EntityId entity;
    if (subject.Value == nullptr)
        return WithoutValue(subject);
    if (!subject.Value->TryGetEntity(entity)
        || !EntityMatches(context.Entities, entity, condition.Components,
                          condition.HasTags ? &condition.Tags : nullptr, context.Tags))
        return ConditionAnswer::No;
    return Both(TagValuesFit(condition.Carries, entity, true, context),
                TagValuesFit(condition.Lacks, entity, false, context));
}

ConditionAnswer AuthoredEvaluator::TagFits(const CompiledAuthoredCondition& condition,
                                           const AuthoredReadContext& context)
{
    AuthoredValue scratch;
    const AuthoredReading subject = Find(condition.Subject, context, 0, scratch);
    GameplayTagId tag;
    if (subject.Value == nullptr)
        return WithoutValue(subject);
    return YesIf(subject.Value->TryGetTag(tag) && context.Tags != nullptr
                 && condition.Tags.Matches(tag, *context.Tags));
}

ConditionAnswer AuthoredEvaluator::Combined(std::span<const CompiledAuthoredCondition> table,
                                            std::span<const std::uint16_t> conditions, ConditionAnswer decisive,
                                            const AuthoredReadContext& context)
{
    ConditionAnswer answer = Opposite(decisive);
    for (const std::uint16_t condition : conditions)
    {
        const ConditionAnswer each = Answer(table, condition, context);
        if (each == decisive)
            return decisive;
        if (each == ConditionAnswer::NotKnown)
            answer = ConditionAnswer::NotKnown;
    }
    return answer;
}

ConditionAnswer AuthoredEvaluator::Answer(std::span<const CompiledAuthoredCondition> table, std::uint16_t index,
                                          const AuthoredReadContext& context)
{
    if (index >= table.size() || !table[index].Resolved)
        return ConditionAnswer::NotKnown;
    const CompiledAuthoredCondition& condition = table[index];
    switch (condition.Kind)
    {
    case AuthoredConditionKind::Compare: return Compared(condition, context);
    case AuthoredConditionKind::Entity: return EntityFits(condition, context);
    case AuthoredConditionKind::Tag: return TagFits(condition, context);
    case AuthoredConditionKind::All: return Combined(table, condition.Children, ConditionAnswer::No, context);
    case AuthoredConditionKind::Any: return Combined(table, condition.Children, ConditionAnswer::Yes, context);
    case AuthoredConditionKind::Not:
        return condition.Children.empty() ? ConditionAnswer::NotKnown
                                          : Opposite(Answer(table, condition.Children.front(), context));
    }
    return ConditionAnswer::NotKnown;
}

ConditionAnswer AuthoredEvaluator::AnswerAll(std::span<const CompiledAuthoredCondition> table,
                                             std::span<const std::uint16_t> required,
                                             const AuthoredReadContext& context)
{
    return Combined(table, required, ConditionAnswer::No, context);
}

std::optional<std::uint16_t> AuthoredEvaluator::FirstUnmet(std::span<const CompiledAuthoredCondition> table,
                                                           std::span<const std::uint16_t> required,
                                                           const AuthoredReadContext& context)
{
    for (const std::uint16_t condition : required)
        if (Answer(table, condition, context) != ConditionAnswer::Yes)
            return condition;
    return std::nullopt;
}

VerbAnswer AuthoredEvaluator::ReadVerbInputs(const CompiledVerbBinding& binding,
                                             std::span<const CompiledAuthoredValue> inputs,
                                             const AuthoredReadContext& context)
{
    VerbInputs.resize(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i)
        if (!Read(inputs[i], context, VerbInputs[i]))
            return VerbArgumentAnswer(VerbAdmission::InvalidArguments,
                                      binding.Inputs[i].Destinations.front().ArgumentSlot);
    return {};
}

VerbAnswer AuthoredEvaluator::Invoke(VerbDispatcher& verbs, const CompiledVerbBinding& binding,
                                     std::span<const CompiledAuthoredValue> inputs, const AuthoredReadContext& context,
                                     const VerbInvocationSource& source, AuthoredValue* result)
{
    const VerbAnswer read = ReadVerbInputs(binding, inputs, context);
    return read.Accepted() ? AnswerOf(verbs.Invoke(binding, VerbInputs, source, result)) : read;
}

VerbAnswer AuthoredEvaluator::AcquireLease(VerbDispatcher& verbs, const CompiledVerbBinding& binding,
                                           std::span<const CompiledAuthoredValue> inputs,
                                           const AuthoredReadContext& context, const LeaseOwner& owner,
                                           const VerbInvocationSource& source)
{
    const VerbAnswer read = ReadVerbInputs(binding, inputs, context);
    return read.Accepted() ? AnswerOf(verbs.AcquireLease(binding, VerbInputs, owner, source)) : read;
}
