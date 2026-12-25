#pragma once

#include <authored/AuthoredComparison.h>
#include <authored/AuthoredValueDesc.h>
#include <gameplay_tags/GameplayTagQueryNames.h>
#include <math/ValueBounds.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A condition as content writes it, beside AuthoredValueDesc.

// How deep all, any and not may nest; deeper is refused where it is read.
inline constexpr std::size_t kAuthoredConditionDepth = 8;

enum class AuthoredConditionForm : std::uint8_t
{
    // {entity, has, tags}: an entity carries every listed component and matches a tag query.
    Entity,
    // {tag, tags}: a gameplay tag matches a tag query, hierarchically.
    Tag,
    // {gone}: an entity ended, or was never given.
    Gone,
    // {query, arguments, expect or require}: an answer lies within bounds; true and false read as 1 and 0.
    Query,
    // {value, at_least, at_most, above, below, equals, not_equals}: a value set against others.
    Compare,
    All,
    Any,
    Not,
    // Written wrongly. It is kept, and never passes, so what it guards does not run without it.
    Unreadable,
};

struct AuthoredComparisonDesc
{
    AuthoredCompare Compare = AuthoredCompare::Equals;
    AuthoredValueDesc With;
};

struct AuthoredConditionDesc
{
    AuthoredConditionForm Form = AuthoredConditionForm::Entity;
    // The entity, tag, answer or value it is about.
    AuthoredValueDesc Subject;
    // Entity.
    std::vector<std::string> Components;
    // Entity and Tag.
    GameplayTagQueryNames Tags;
    // Query: none is true, and a number needs one.
    std::optional<ValueBounds> Require;
    // Compare: every one must hold.
    std::vector<AuthoredComparisonDesc> Comparisons;
    // All, Any, and the one Not turns round.
    std::vector<AuthoredConditionDesc> Children;
};

bool ReadAuthoredCondition(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
                           const AuthoredDescReading& reading);

// The list under `member`, or nothing. One that is not a list becomes one condition that never passes.
bool ReadAuthoredConditions(const JsonValue& object, std::string_view member, std::string_view where,
                            std::vector<AuthoredConditionDesc>& out, const AuthoredDescReading& reading);
