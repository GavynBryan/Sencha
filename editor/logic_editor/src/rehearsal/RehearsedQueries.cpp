#include "rehearsal/RehearsedQueries.h"

#include "rehearsal/RehearsalStandIns.h"

#include <utility>

RehearsedQueries::RehearsedQueries(const RehearsalStandIns& standIns, AuthoredQueryDispatcher& queries)
    : StandIns(standIns)
    , Queries(queries.Registry())
{
    // None may move once it is bound.
    for (const AuthoredQueryId query : Queries.Live())
        Questions.push_back({ .Of = this, .Query = query });
    for (const Question& question : Questions)
        Bound.push_back(queries.Bind<&RehearsedQueries::Answer>(question.Query, question));
}

AuthoredQueryStatus RehearsedQueries::Answer(const Question& question, std::span<const AuthoredValue> arguments,
                                             AuthoredValue& result)
{
    RehearsedQueries& self = *question.Of;
    const AuthoredQueryDefinition& query = *self.Queries.Get(question.Query);
    RehearsedCall call{ .Name = query.Name, .Given = self.StandIns.ArgumentsText(query.Arguments.Children, arguments) };
    const RehearsedAnswer* decided = self.Answers.For(call);
    if (decided != nullptr)
        result = decided->Value;
    (void)self.Calls.Note({ .Call = std::move(call) });
    return decided != nullptr ? AuthoredQueryStatus::Value : AuthoredQueryStatus::NotYetKnown;
}
