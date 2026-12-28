#pragma once

#include "rehearsal/RehearsedCalls.h"

#include <authored/AuthoredQueryDispatcher.h>
#include <authored/AuthoredValue.h>

#include <span>
#include <vector>

class RehearsalStandIns;

// Stands behind every query there is while a graph is rehearsed. Until someone decides what one answers, that is not
// known: nothing is guessed on a graph's behalf.
class RehearsedQueries
{
public:
    // Stands behind `queries` for as long as it lives, which has to be the shorter of the two.
    RehearsedQueries(const RehearsalStandIns& standIns, AuthoredQueryDispatcher& queries);
    RehearsedQueries(const RehearsedQueries&) = delete;
    RehearsedQueries& operator=(const RehearsedQueries&) = delete;

    DecisionsByCall<RehearsedAnswer> Answers;

    struct Asked
    {
        RehearsedCall Call;
    };
    // What the graph was only looked at for counts too: what it will ask can be answered before it does.
    [[nodiscard]] const RehearsedCallList<Asked>& AskedSoFar() const { return Calls; }

private:
    // One query, which its dispatcher asks without naming it.
    struct Question
    {
        RehearsedQueries* Of = nullptr;
        AuthoredQueryId Query;
    };
    static AuthoredQueryStatus Answer(const Question& question, std::span<const AuthoredValue> arguments,
                                      AuthoredValue& result);

    const RehearsalStandIns& StandIns;
    const AuthoredQueryRegistry& Queries;
    RehearsedCallList<Asked> Calls;
    std::vector<Question> Questions;
    std::vector<AuthoredQueryBindingToken> Bound;
};
