#pragma once

#include <authored/AuthoredCondition.h>
#include <authored/VerbDispatcher.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class AuthoredQueryDispatcher;
class GameplayTagRegistry;
class World;

// What reading a value came to. Without a `Value` there is nothing there, unless
// `Known` is false: then there may be, and it cannot be told yet.
struct AuthoredReading
{
    const AuthoredValue* Value = nullptr;
    bool Known = true;

    [[nodiscard]] static AuthoredReading Nothing() { return { .Value = nullptr, .Known = true }; }
    [[nodiscard]] static AuthoredReading NotKnown() { return { .Value = nullptr, .Known = false }; }
};

// The values one producer offers by index: a response's ports, an ability's locals.
class AuthoredInputs
{
public:
    // The value stays where the producer keeps it, or is built in `scratch`. Valid until either changes.
    [[nodiscard]] virtual AuthoredReading Find(std::uint16_t input, AuthoredValue& scratch) const = 0;

protected:
    ~AuthoredInputs() = default;
};

struct AuthoredReadContext
{
    const World& Entities;
    const AuthoredQueryDispatcher* Queries = nullptr;
    const GameplayTagRegistry* Tags = nullptr;
    const AuthoredInputs& Inputs;
};

enum class ConditionAnswer : std::uint8_t
{
    No,
    Yes,
    // Passes nothing, and neither does its opposite.
    NotKnown,
};

// Reads compiled values, answers compiled conditions, and invokes verbs with what
// it read. Owner-thread. Holds scratch, so a warmed one allocates nothing of its own.
class AuthoredEvaluator
{
public:
    // False, and `out` holds nothing, when there is no value to give.
    [[nodiscard]] bool Read(const CompiledAuthoredValue& value, const AuthoredReadContext& context, AuthoredValue& out);

    [[nodiscard]] ConditionAnswer Answer(std::span<const CompiledAuthoredCondition> table, std::uint16_t condition,
                                         const AuthoredReadContext& context);
    // Yes when every one of `required` does, no when any answers no.
    [[nodiscard]] ConditionAnswer AnswerAll(std::span<const CompiledAuthoredCondition> table,
                                            std::span<const std::uint16_t> required,
                                            const AuthoredReadContext& context);
    // The first of `required` that does not answer yes; none when all of them do.
    [[nodiscard]] std::optional<std::uint16_t> FirstUnmet(std::span<const CompiledAuthoredCondition> table,
                                                          std::span<const std::uint16_t> required,
                                                          const AuthoredReadContext& context);

    // `inputs` in the binding's input order. InvalidArguments, naming the argument, when one has no value.
    [[nodiscard]] VerbAnswer Invoke(VerbDispatcher& verbs, const CompiledVerbBinding& binding,
                                    std::span<const CompiledAuthoredValue> inputs, const AuthoredReadContext& context,
                                    const VerbInvocationSource& source, AuthoredValue* result = nullptr);
    [[nodiscard]] VerbAnswer AcquireLease(VerbDispatcher& verbs, const CompiledVerbBinding& binding,
                                          std::span<const CompiledAuthoredValue> inputs,
                                          const AuthoredReadContext& context, const LeaseOwner& owner,
                                          const VerbInvocationSource& source);

private:
    // The value where it already is: in `value` itself, with its producer, or built in `scratch`.
    [[nodiscard]] AuthoredReading Find(const CompiledAuthoredValue& value, const AuthoredReadContext& context,
                                       std::uint32_t depth, AuthoredValue& scratch);
    [[nodiscard]] AuthoredReading Ask(const CompiledAuthoredValue& value, const AuthoredReadContext& context,
                                      std::uint32_t depth, AuthoredValue& answer);
    // The same, and always in `out`.
    [[nodiscard]] AuthoredReading ReadInto(const CompiledAuthoredValue& value, const AuthoredReadContext& context,
                                           std::uint32_t depth, AuthoredValue& out);
    [[nodiscard]] VerbAnswer ReadVerbInputs(const CompiledVerbBinding& binding,
                                            std::span<const CompiledAuthoredValue> inputs,
                                            const AuthoredReadContext& context);

    [[nodiscard]] ConditionAnswer Compared(const CompiledAuthoredCondition& condition,
                                           const AuthoredReadContext& context);
    [[nodiscard]] ConditionAnswer EntityFits(const CompiledAuthoredCondition& condition,
                                             const AuthoredReadContext& context);
    [[nodiscard]] ConditionAnswer TagFits(const CompiledAuthoredCondition& condition,
                                          const AuthoredReadContext& context);
    // Whether `entity` holds, or lacks, every tag the values name.
    [[nodiscard]] ConditionAnswer TagValuesFit(std::span<const CompiledAuthoredValue> values, EntityId entity,
                                               bool held, const AuthoredReadContext& context);
    // The conditions in order until one answers `decisive`, which settles it.
    [[nodiscard]] ConditionAnswer Combined(std::span<const CompiledAuthoredCondition> table,
                                           std::span<const std::uint16_t> conditions, ConditionAnswer decisive,
                                           const AuthoredReadContext& context);

    std::vector<AuthoredValue> VerbInputs;
    // One argument pack per query nesting depth.
    std::vector<std::vector<AuthoredValue>> QueryArguments;
};
