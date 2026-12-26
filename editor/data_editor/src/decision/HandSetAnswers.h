#pragma once

#include <authored/AuthoredQueryDispatcher.h>
#include <logic/selection/SelectionTable.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// Answers a selection table's questions with numbers set by hand, in place of the queries they ask. What asks them
// cannot tell the difference. The table, dispatcher and entities must outlive it.
class HandSetAnswers
{
public:
    // `entities` stand for the table's, in its order.
    HandSetAnswers(AuthoredQueryDispatcher& dispatcher, const SelectionTable& table, std::span<const EntityId> entities);

    HandSetAnswers(const HandSetAnswers&) = delete;
    HandSetAnswers& operator=(const HandSetAnswers&) = delete;

    // By hand from here on; until then its query is asked as the dispatcher had it.
    void Take(std::uint32_t question);
    // A yes is 1 and a no is 0; nothing is no answer.
    void Set(std::uint32_t question, std::optional<double> value);

private:
    struct Taken
    {
        AuthoredArguments Arguments;
        std::uint32_t Question = 0;
        AuthoredValue Answer;
    };
    // Every question taken of one query, which tells them apart by their arguments.
    struct TakenQuery
    {
        AuthoredQueryId Query;
        std::vector<Taken> Questions;
        AuthoredQueryBindingToken Binding;
    };

    static AuthoredQueryStatus Answer(const TakenQuery& query, std::span<const AuthoredValue> arguments,
                                      AuthoredValue& result);
    [[nodiscard]] TakenQuery& Of(AuthoredQueryId query);

    AuthoredQueryDispatcher& Dispatcher;
    const SelectionTable& Table;
    std::span<const EntityId> Entities;
    // Each at an address of its own, which its binding holds.
    std::vector<std::unique_ptr<TakenQuery>> Queries;
};
