#pragma once

#include <authored/AuthoredComparison.h>
#include <authored/AuthoredCondition.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbBinding.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <gameplay_tags/GameplayTagQueryNames.h>
#include <math/ValueBounds.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// An authored response: conditions, then verbs in order, reading the ports its
// producer offers. Desc types are what content says, World-independent; the
// Compiled ones are what one World made of it. docs/gameplay/responses.md.

// What a producer offers a sequence to read, by name, as the kind of field it
// is: the producer's own fixed ports, then whatever its event's payload declares.
struct SequencePort
{
    std::string_view Name;
    DataFieldKind Kind = DataFieldKind::Entity;
    // For a vector.
    std::uint32_t VectorLength = 0;
    // For a choice: the declaration's own, valid as long as it is.
    std::span<const DataEnumChoice> Choices{};
};

[[nodiscard]] DataFieldSchema SequencePortField(const SequencePort& port);

inline constexpr std::uint8_t kNoSequencePort = 0xFF;
// How deep a condition's all, any and not may nest; deeper is refused where it is read.
inline constexpr std::size_t kSequenceConditionDepth = 8;
inline constexpr std::uint32_t kNoSequenceResult = 0xFFFFFFFFu;

enum class SequenceValueSource : std::uint8_t
{
    // A verb-binding constant: {const}, {tag}, {data}, {asset}, {entity}.
    Constant,
    // {port: name}, read from the producer.
    Port,
    // {query: name, arguments: {...}, member: name}, asked when the command runs.
    Query,
    // {result: name, member: name}, what an earlier command of this run answered.
    Result,
};

struct SequenceArgumentDesc;

struct SequenceValueDesc
{
    SequenceValueSource Source = SequenceValueSource::Constant;
    VerbBindingArgument Constant;
    // The port's, the query's or the result's name.
    std::string Name;
    std::vector<SequenceArgumentDesc> Arguments;
    // A record answer's or result's member the value is.
    std::string Member;
    // A vector given in this entity port's frame, turned into world space.
    std::string Frame;
    std::optional<double> Scale;

    [[nodiscard]] bool IsPlainConstant() const
    {
        return Source == SequenceValueSource::Constant && Frame.empty() && !Scale;
    }
};

struct SequenceArgumentDesc
{
    std::string Key;
    SequenceValueDesc Value;
};

enum class SequenceConditionKind : std::uint8_t
{
    // An entity port carries every listed component and matches a tag query.
    Entity,
    // A query's answer lies within bounds; true and false read as 1 and 0.
    Query,
    // A gameplay-tag port's tag matches a tag query, hierarchically.
    Tag,
    // A value set against others: {value, at_least, at_most, above, below, equals, not_equals}.
    Compare,
    All,
    Any,
    Not,
    // Written wrongly. It is kept, and never passes, so what it guards does not run without it.
    Unreadable,
};

struct SequenceComparisonDesc
{
    AuthoredCompare Compare = AuthoredCompare::Equals;
    SequenceValueDesc With;
};

struct SequenceConditionDesc
{
    SequenceConditionKind Kind = SequenceConditionKind::Entity;
    std::string Port;
    std::vector<std::string> Components;
    GameplayTagQueryNames Tags;
    std::string Query;
    std::vector<SequenceArgumentDesc> Arguments;
    ValueBounds Require = ValueBounds::Exactly(1.0);
    bool RequireAuthored = false;
    // Compare.
    SequenceValueDesc Value;
    std::vector<SequenceComparisonDesc> Comparisons;
    // All, Any, and the one Not turns round.
    std::vector<SequenceConditionDesc> Children;
};

enum class SequenceFailurePolicy : std::uint8_t
{
    Continue,
    Stop,
};

struct SequenceCommandDesc
{
    std::string Verb;
    std::vector<SequenceArgumentDesc> Arguments;
    SequenceFailurePolicy OnFailure = SequenceFailurePolicy::Continue;
    // What its verb's result is called for the rest of the run; empty when unnamed.
    std::string As;
    // False when written wrongly: it fails in its turn, under `OnFailure`, which is Stop when that cannot be told.
    bool Readable = true;
};

struct VerbSequenceDesc
{
    std::vector<SequenceConditionDesc> Conditions;
    std::vector<SequenceCommandDesc> Commands;
};

// The authored form: {"conditions": [...], "commands": [...]}. Every element is
// read even after one fails, so each problem is reported; a malformed element is
// left out of `out`. Asset and data references are appended to `dependencies`.
bool ReadVerbSequence(const JsonValue& authored,
                      VerbSequenceDesc& out,
                      std::vector<AssetRef>& dependencies,
                      std::vector<std::string>& errors);

[[nodiscard]] JsonValue EmptyVerbSequence();

struct CompiledSequenceCommand
{
    std::string Verb;
    // False when the verb or an argument did not compile: running it fails the
    // command, under its failure policy, rather than skipping it unseen.
    bool Resolved = false;
    CompiledVerbBinding Binding;
    // One per binding input, in the binding's input order.
    std::vector<CompiledAuthoredValue> Inputs;
    SequenceFailurePolicy OnFailure = SequenceFailurePolicy::Continue;
    // The result slot its verb's answer is written to, or none.
    std::uint32_t Result = kNoSequenceResult;
};

// Its values read inputs in one order: the ports it compiled against, then the
// results its commands name.
struct CompiledVerbSequence
{
    std::uint16_t Ports = 0;
    std::vector<CompiledAuthoredCondition> Conditions;
    // The conditions that must hold, in authored order; the rest are their children.
    std::vector<std::uint16_t> Required;
    std::vector<CompiledSequenceCommand> Commands;
    // How many results its commands name: one slot each, for one run.
    std::uint32_t Results = 0;
};
