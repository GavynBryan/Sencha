#include "data/MeasuredNames.h"

#include <spatial/candidates/CandidateCatalogs.h>

#include <algorithm>

const std::vector<std::string>& MeasuredNames::In(std::string_view catalog) const
{
    auto listed = Listed.find(catalog);
    if (listed == Listed.end())
        listed = Listed.emplace(catalog, List(catalog)).first;
    return listed->second;
}

std::vector<std::string> MeasuredNames::List(std::string_view catalog) const
{
    std::vector<std::string> names;
    if (catalog == kCandidateMeasureNames)
        for (const CandidateMeasureId id : Candidates.Measures().Live())
            names.push_back(Candidates.Measures().Get(id)->Name);
    if (catalog == kMeasurableQueryNames && Queries != nullptr)
        for (const AuthoredQueryId id : Queries->Live())
            if (MeasuredKindOf(Queries->Get(id)->Result.Kind))
                names.push_back(Queries->Get(id)->Name);
    std::ranges::sort(names);
    return names;
}

std::optional<MeasuredKind> MeasuredNames::AnswerTo(const DataFieldSchema& record, const JsonValue& rule) const
{
    const auto question = std::ranges::find_if(record.Children, [](const DataFieldSchema& member) {
        return !member.Reference.NamedIn.empty();
    });
    const JsonValue* asked = question != record.Children.end() && rule.IsObject() ? rule.Find(question->Key) : nullptr;
    if (asked == nullptr || !asked->IsString())
        return std::nullopt;
    if (question->Reference.NamedIn == kCandidateMeasureNames)
    {
        const CandidateMeasureDefinition* measure =
            Candidates.Measures().Get(Candidates.Measures().Find(asked->AsString()));
        if (measure == nullptr)
            return std::nullopt;
        if (measure->KindOnceBound == nullptr)
            return measure->Value;
        const JsonValue* arguments = rule.Find("arguments");
        return arguments != nullptr ? AnswerTo(measure->Arguments, *arguments) : std::nullopt;
    }
    const AuthoredQueryDefinition* query = Queries != nullptr ? Queries->Get(Queries->Find(asked->AsString())) : nullptr;
    return query != nullptr ? MeasuredKindOf(query->Result.Kind) : std::nullopt;
}
