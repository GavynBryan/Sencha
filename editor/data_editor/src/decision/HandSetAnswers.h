#pragma once

#include <authored/AuthoredQueryDispatcher.h>
#include <logic/selection/SelectionTable.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// Answers a selection table's questions, those taken with numbers set by hand and the rest as `others` does. What asks
// them cannot tell the difference. The table, `others` and the entities must outlive it.
class HandSetAnswers
{
public:
    // `entities` stand for the table's, in its order.
    HandSetAnswers(const AuthoredQueryDispatcher& others, const SelectionTable& table, std::span<const EntityId> entities);

    HandSetAnswers(const HandSetAnswers&) = delete;
    HandSetAnswers& operator=(const HandSetAnswers&) = delete;

    void Take(std::uint32_t question);
    // For a question taken. A yes is 1 and a no is 0; nothing is no answer.
    void Set(std::uint32_t question, std::optional<double> value);

    [[nodiscard]] const AuthoredQueryDispatcher* Queries() const { return &Dispatcher; }

private:
    struct Taken
    {
        AuthoredArguments Arguments;
        std::uint32_t Question = 0;
        AuthoredValue Answer;
    };
    // One query, whose questions differ by their arguments.
    struct AskedQuery
    {
        AuthoredQueryHandle Query;
        const AuthoredQueryDispatcher* Others = nullptr;
        std::vector<Taken> ByHand;
        AuthoredQueryBindingToken Binding;
    };

    static AuthoredQueryStatus Evaluate(const AskedQuery& query, std::span<const AuthoredValue> arguments,
                                        AuthoredValue& result);
    [[nodiscard]] AskedQuery& QueryOf(std::uint32_t question);

    AuthoredQueryDispatcher Dispatcher;
    const SelectionTable& Table;
    std::span<const EntityId> Entities;
    // Each at an address of its own, which its binding holds.
    std::vector<std::unique_ptr<AskedQuery>> Asked;
};
