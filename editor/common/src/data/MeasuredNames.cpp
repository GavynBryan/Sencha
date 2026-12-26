#include "data/MeasuredNames.h"

#include <spatial/candidates/CandidateCatalogs.h>

#include <algorithm>

std::vector<std::string> MeasuredNames::In(DataNamedIn names) const
{
    std::vector<std::string> found;
    if (names == DataNamedIn::CandidateMeasures)
        for (const CandidateMeasureId id : Candidates.Measures().Live())
            found.push_back(Candidates.Measures().Get(id)->Name);
    if (names == DataNamedIn::MeasuringQueries && Queries != nullptr)
        for (const AuthoredQueryId id : Queries->Live())
            if (MeasuredKindOf(Queries->Get(id)->Result.Kind))
                found.push_back(Queries->Get(id)->Name);
    std::ranges::sort(found);
    return found;
}

std::optional<MeasuredKind> MeasuredNames::KindOf(DataNamedIn names, std::string_view name) const
{
    if (names == DataNamedIn::CandidateMeasures)
    {
        const CandidateMeasureDefinition* measure = Candidates.Measures().Get(Candidates.Measures().Find(name));
        return measure != nullptr && measure->KindOnceBound == nullptr ? std::optional(measure->Value) : std::nullopt;
    }
    if (names != DataNamedIn::MeasuringQueries || Queries == nullptr)
        return std::nullopt;
    const AuthoredQueryDefinition* query = Queries->Get(Queries->Find(name));
    return query != nullptr ? MeasuredKindOf(query->Result.Kind) : std::nullopt;
}
