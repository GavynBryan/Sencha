#include "decision/HandSetAnswers.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
AuthoredValue ValueOf(DataFieldKind kind, double number)
{
    switch (kind)
    {
    case DataFieldKind::Bool: return AuthoredValue::Bool(number != 0.0);
    case DataFieldKind::Int:  return AuthoredValue::Int(std::llround(number));
    default:                  return AuthoredValue::Float(number);
    }
}
} // namespace

HandSetAnswers::HandSetAnswers(const AuthoredQueryDispatcher& others, const SelectionTable& table,
                               std::span<const EntityId> entities)
    : Dispatcher(others.Registry())
    , Table(table)
    , Entities(entities)
{
    for (const SelectionQuestion& question : Table.Questions())
    {
        const AuthoredQueryHandle& query = question.Call.Query;
        if (std::ranges::any_of(Asked, [&](const auto& asked) { return asked->Query.Slot == query.Slot; }))
            continue;
        AskedQuery& asked = *Asked.emplace_back(std::make_unique<AskedQuery>());
        asked.Query = query;
        asked.Others = &others;
        asked.Binding = Dispatcher.Bind<&HandSetAnswers::Evaluate>(query.Slot, asked);
    }
}

HandSetAnswers::AskedQuery& HandSetAnswers::QueryOf(std::uint32_t question)
{
    const AuthoredQueryId query = Table.Questions()[question].Call.Query.Slot;
    return **std::ranges::find_if(Asked, [&](const auto& asked) { return asked->Query.Slot == query; });
}

void HandSetAnswers::Take(std::uint32_t question)
{
    const SelectionQuestion& asked = Table.Questions()[question];
    AuthoredArguments arguments = asked.Call.Arguments;
    for (std::size_t index = 0; index < asked.EntitySlots.size(); ++index)
        arguments.Set(asked.EntitySlots[index], AuthoredValue::Entity(Entities[asked.Entities[index]]));
    QueryOf(question).ByHand.push_back({ .Arguments = std::move(arguments), .Question = question, .Answer = {} });
}

void HandSetAnswers::Set(std::uint32_t question, std::optional<double> value)
{
    AskedQuery& query = QueryOf(question);
    const DataFieldKind kind = Dispatcher.Registry().Get(query.Query.Slot)->Result.Kind;
    std::ranges::find(query.ByHand, question, &Taken::Question)->Answer = value ? ValueOf(kind, *value) : AuthoredValue{};
}

AuthoredQueryStatus HandSetAnswers::Evaluate(const AskedQuery& query, std::span<const AuthoredValue> arguments,
                                             AuthoredValue& result)
{
    const auto taken = std::ranges::find_if(query.ByHand, [&](const Taken& each) {
        return std::ranges::equal(each.Arguments.Values(), arguments);
    });
    if (taken == query.ByHand.end())
        return query.Others->Evaluate(query.Query, arguments, result);
    if (taken->Answer.IsNone())
        return AuthoredQueryStatus::Unavailable;
    result = taken->Answer;
    return AuthoredQueryStatus::Value;
}
