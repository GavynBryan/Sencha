#pragma once

#include <authored/AuthoredQueryRegistry.h>
#include <core/metadata/DataSchema.h>
#include <math/ConsiderationRule.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class CandidateCatalogs;

// What a rule may ask, by name, and whether each answers a number, a fraction or a yes or no.
class MeasuredNames
{
public:
    // Without `queries` no query is known, and a rule that asks one is shown as it is written.
    MeasuredNames(const CandidateCatalogs& candidates, const AuthoredQueryRegistry* queries)
        : Candidates(candidates)
        , Queries(queries)
    {
    }

    // In alphabetical order; empty when nothing of the kind is known.
    [[nodiscard]] std::vector<std::string> In(DataNamedIn names) const;
    [[nodiscard]] std::optional<MeasuredKind> KindOf(DataNamedIn names, std::string_view name) const;

private:
    const CandidateCatalogs& Candidates;
    const AuthoredQueryRegistry* Queries;
};
