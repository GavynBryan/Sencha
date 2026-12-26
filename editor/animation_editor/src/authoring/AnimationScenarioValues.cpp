#include "authoring/AnimationScenarioValues.h"

#include <anim/AnimFactEvaluation.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <cmath>

namespace
{
double AsNumber(const AnimationScenarioValue& value)
{
    return value.Type == AnimationScenarioValue::Kind::Bool ? (value.Bool ? 1.0 : 0.0)
                                                           : value.Number;
}
} // namespace

std::string_view ScenarioValueKindName(const AnimationScenarioValue& value)
{
    switch (value.Type)
    {
    case AnimationScenarioValue::Kind::Bool: return "a bool";
    case AnimationScenarioValue::Kind::Number: return "a number";
    case AnimationScenarioValue::Kind::Name: return "a name";
    }
    return "a value";
}

std::optional<std::uint32_t> EncodeScenarioValue(const AnimationScenarioValue& value, AnimFactKind kind,
                                                 const GameplayTagRegistry* tags)
{
    const bool numeric = value.Type != AnimationScenarioValue::Kind::Name;
    switch (kind)
    {
    case AnimFactKind::Bool:
        return numeric ? std::optional(AnimFactFromBool(AsNumber(value) != 0.0)) : std::nullopt;
    case AnimFactKind::Float:
        return numeric ? std::optional(AnimFactFromFloat(static_cast<float>(AsNumber(value))))
                       : std::nullopt;
    case AnimFactKind::Int:
        return numeric ? std::optional(AnimFactFromInt(
                             static_cast<std::int32_t>(std::lround(AsNumber(value)))))
                       : std::nullopt;
    case AnimFactKind::Tag:
    {
        if (value.Type != AnimationScenarioValue::Kind::Name || tags == nullptr)
            return std::nullopt;
        const GameplayTagId tag = tags->FindTag(value.Name);
        return tag.IsValid() ? std::optional(tag.Value) : std::nullopt;
    }
    case AnimFactKind::TagSet:
        return std::nullopt;
    }
    return std::nullopt;
}

AnimFactKind FactKindOfParameter(AnimRequestParamKind kind)
{
    switch (kind)
    {
    case AnimRequestParamKind::Float: return AnimFactKind::Float;
    case AnimRequestParamKind::Int: return AnimFactKind::Int;
    case AnimRequestParamKind::Bool: return AnimFactKind::Bool;
    case AnimRequestParamKind::Tag: return AnimFactKind::Tag;
    }
    return AnimFactKind::Float;
}
