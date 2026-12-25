#pragma once

#include <authored/AuthoredComparison.h>
#include <authored/AuthoredQueryId.h>
#include <authored/AuthoredValue.h>
#include <ecs/ComponentId.h>
#include <gameplay_tags/GameplayTagQuery.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Values and conditions as one World compiled them. What they read by index (a
// port, a local, an earlier result) is the reader's own: AuthoredInputs.
// docs/gameplay/authored-api.md, "Values and conditions".

inline constexpr std::uint16_t kNoAuthoredInput = 0xFFFF;
// How deep a query may be asked with another's answer. A compiler refuses more; an evaluator answers nothing.
inline constexpr std::uint32_t kAuthoredQueryDepth = 8;

enum class AuthoredValueSource : std::uint8_t
{
    Constant,
    Input,
    Query,
};

struct CompiledAuthoredValue
{
    AuthoredValueSource Source = AuthoredValueSource::Constant;
    AuthoredValue Constant;
    std::uint16_t Input = kNoAuthoredInput;
    AuthoredQueryHandle Query;
    // One per argument the query declares, in its order.
    std::vector<CompiledAuthoredValue> Arguments;
    // Which member of a record the value is; none for the whole of it.
    std::int32_t Member = -1;
    // An entity input whose frame the vector is given in, turned into world space.
    std::uint16_t Frame = kNoAuthoredInput;
    std::optional<float> Scale;
};

[[nodiscard]] inline CompiledAuthoredValue CompiledInputValue(std::uint16_t input)
{
    CompiledAuthoredValue value;
    value.Source = AuthoredValueSource::Input;
    value.Input = input;
    return value;
}

struct CompiledAuthoredComparison
{
    AuthoredCompare Compare = AuthoredCompare::Equals;
    CompiledAuthoredValue With;
};

enum class AuthoredConditionKind : std::uint8_t
{
    // Every one of `Comparisons` holds of the subject, read once.
    Compare,
    // The subject is an entity that carries `Components` and matches `Tags`, `Carries` and `Lacks`.
    Entity,
    // The subject is a gameplay tag that matches `Tags`, hierarchically.
    Tag,
    // The subject names no entity, or one that ended. One whose zone is not loaded is not gone.
    Gone,
    All,
    Any,
    // `Children` holds the one it turns round.
    Not,
};

struct CompiledAuthoredCondition
{
    // What a trace calls it; empty where content gives it no name.
    std::string Key;
    AuthoredConditionKind Kind = AuthoredConditionKind::Compare;
    // False when the World it compiled against could not resolve it: it is then never known.
    bool Resolved = true;
    CompiledAuthoredValue Subject;
    std::vector<CompiledAuthoredComparison> Comparisons;
    std::vector<ComponentId> Components;
    GameplayTagQuery Tags;
    bool HasTags = false;
    // Tag values the entity must carry, and must not. One that names no tag asks nothing.
    std::vector<CompiledAuthoredValue> Carries;
    std::vector<CompiledAuthoredValue> Lacks;
    // Indices into the table this condition is in.
    std::vector<std::uint16_t> Children;
};
