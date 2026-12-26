#include "decision/HandSetAnswers.h"

#include <algorithm>
#include <cmath>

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

HandSetAnswers::HandSetAnswers(AuthoredQueryDispatcher& dispatcher, const SelectionTable& table,
                               std::span<const EntityId> entities)
    : Dispatcher(dispatcher)
    , Table(table)
    , Entities(entities)
{
}

HandSetAnswers::TakenQuery& HandSetAnswers::Of(AuthoredQueryId query)
{
    const auto found = std::ranges::find_if(Queries, [&](const auto& taken) { return taken->Query == query; });
    if (found != Queries.end())
        return **found;
    TakenQuery& taken = *Queries.emplace_back(std::make_unique<TakenQuery>());
    taken.Query = query;
    taken.Binding = Dispatcher.Bind<&HandSetAnswers::Answer>(query, taken);
    return taken;
}

void HandSetAnswers::Take(std::uint32_t question)
{
    const SelectionQuestion& asked = Table.Questions()[question];
    AuthoredArguments arguments = asked.Call.Arguments;
    for (std::size_t index = 0; index < asked.EntitySlots.size(); ++index)
        arguments.Set(asked.EntitySlots[index], AuthoredValue::Entity(Entities[asked.Entities[index]]));
    Of(asked.Call.Query.Slot).Questions.push_back({ .Arguments = std::move(arguments), .Question = question, .Answer = {} });
}

void HandSetAnswers::Set(std::uint32_t question, std::optional<double> value)
{
    const AuthoredQueryId query = Table.Questions()[question].Call.Query.Slot;
    std::vector<Taken>& questions = Of(query).Questions;
    const auto taken = std::ranges::find(questions, question, &Taken::Question);
    if (taken != questions.end())
        taken->Answer = value ? ValueOf(Dispatcher.Registry().Get(query)->Result.Kind, *value) : AuthoredValue{};
}

AuthoredQueryStatus HandSetAnswers::Answer(const TakenQuery& query, std::span<const AuthoredValue> arguments,
                                           AuthoredValue& result)
{
    const auto asked = std::ranges::find_if(query.Questions, [&](const Taken& taken) {
        return std::ranges::equal(taken.Arguments.Values(), arguments);
    });
    if (asked == query.Questions.end() || asked->Answer.IsNone())
        return AuthoredQueryStatus::Unavailable;
    result = asked->Answer;
    return AuthoredQueryStatus::Value;
}
