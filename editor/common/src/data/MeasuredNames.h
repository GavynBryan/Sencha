#pragma once

#include <authored/AuthoredQueryRegistry.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <math/ConsiderationRule.h>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class CandidateCatalogs;

// What a rule may ask, by name, and whether each answers a number, a fraction or a yes or no.
// Lists each catalog once, so whoever wants what was declared since makes another.
class MeasuredNames
{
public:
    // Without `queries` no query is known, and a rule that asks one is shown as it is written.
    MeasuredNames(const CandidateCatalogs& candidates, const AuthoredQueryRegistry* queries)
        : Candidates(candidates)
        , Queries(queries)
    {
    }

    // In alphabetical order; empty when nothing `catalog` names is known (DataReferenceConstraints::NamedIn).
    [[nodiscard]] const std::vector<std::string>& In(std::string_view catalog) const;
    // What the question `rule` asks is answered with, when it asks one that is known.
    [[nodiscard]] std::optional<MeasuredKind> AnswerTo(const DataFieldSchema& record, const JsonValue& rule) const;
    // The constants the question `rule` asks can be given, for the open record it gives them in: nothing for a
    // question that is not known, or a record with other members of its own.
    [[nodiscard]] std::optional<std::vector<DataFieldSchema>> ArgumentsOf(const DataFieldSchema& record,
                                                                          const JsonValue& rule) const;

private:
    // Null when `catalog` does not name queries, or there is no such one.
    [[nodiscard]] const AuthoredQueryDefinition* QueryNamed(std::string_view catalog, std::string_view name) const;
    [[nodiscard]] std::vector<std::string> List(std::string_view catalog) const;

    const CandidateCatalogs& Candidates;
    const AuthoredQueryRegistry* Queries;
    mutable std::map<std::string, std::vector<std::string>, std::less<>> Listed;
};
