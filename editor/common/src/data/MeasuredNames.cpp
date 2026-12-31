#include "data/MeasuredNames.h"

#include <authored/AuthoredQueryCall.h>
#include <spatial/candidates/CandidateCatalogs.h>

#include <algorithm>

namespace
{
bool IsQueryCatalog(std::string_view catalog)
{
    return catalog == kMeasurableQueryNames || catalog == kMeasurableQueryNamesOfOne;
}

struct AskedName
{
    std::string_view Catalog;
    std::string_view Name;
};

// What `rule`, laid out by `record`, asks and where that is named.
std::optional<AskedName> NameAskedBy(const DataFieldSchema& record, const JsonValue& rule)
{
    const auto question = std::ranges::find_if(record.Children, [](const DataFieldSchema& member) {
        return !member.Reference.NamedIn.empty();
    });
    const JsonValue* asked = question != record.Children.end() && rule.IsObject() ? rule.Find(question->Key) : nullptr;
    return asked != nullptr && asked->IsString() ? std::optional(AskedName{ question->Reference.NamedIn, asked->AsString() })
                                                 : std::nullopt;
}

// `argument` as a query's constants spell it: left out when it has no value, and a tag as an object that names it.
DataFieldSchema AsConstant(const DataFieldSchema& argument)
{
    DataFieldSchema constant = UnwrapDataField(argument);
    constant.Key = argument.Key;
    constant.DisplayName = argument.DisplayName;
    constant.Summary = argument.Summary;
    constant.Units = argument.Units;
    constant.Required = argument.Required;
    if (constant.Kind == DataFieldKind::GameplayTag)
    {
        constant.Kind = DataFieldKind::Record;
        constant.Children = { MakeDataField(DataFieldKind::GameplayTag, "tag", "Tag") };
    }
    return constant;
}
} // namespace

const std::vector<std::string>& MeasuredNames::In(std::string_view catalog) const
{
    auto listed = Listed.find(catalog);
    if (listed == Listed.end())
        listed = Listed.emplace(catalog, List(catalog)).first;
    return listed->second;
}

const AuthoredQueryDefinition* MeasuredNames::QueryNamed(std::string_view catalog, std::string_view name) const
{
    return IsQueryCatalog(catalog) && Queries != nullptr ? Queries->Get(Queries->Find(name)) : nullptr;
}

std::vector<std::string> MeasuredNames::List(std::string_view catalog) const
{
    std::vector<std::string> names;
    if (catalog == kCandidateMeasureNames)
        for (const CandidateMeasureId id : Candidates.Measures().Live())
            names.push_back(Candidates.Measures().Get(id)->Name);
    if (IsQueryCatalog(catalog) && Queries != nullptr)
        for (const AuthoredQueryId id : Queries->Live())
            if (MeasuredKindOf(Queries->Get(id)->Result.Kind)
                && (catalog == kMeasurableQueryNames || TakesConstantsAlone(*Queries->Get(id))))
                names.push_back(Queries->Get(id)->Name);
    std::ranges::sort(names);
    return names;
}

std::optional<MeasuredKind> MeasuredNames::AnswerTo(const DataFieldSchema& record, const JsonValue& rule) const
{
    const std::optional<AskedName> asked = NameAskedBy(record, rule);
    if (!asked)
        return std::nullopt;
    if (asked->Catalog == kCandidateMeasureNames)
    {
        const CandidateMeasureDefinition* measure = Candidates.Measures().Get(Candidates.Measures().Find(asked->Name));
        if (measure == nullptr)
            return std::nullopt;
        if (measure->KindOnceBound == nullptr)
            return measure->Value;
        const JsonValue* arguments = rule.Find("arguments");
        return arguments != nullptr ? AnswerTo(measure->Arguments, *arguments) : std::nullopt;
    }
    const AuthoredQueryDefinition* query = QueryNamed(asked->Catalog, asked->Name);
    return query != nullptr ? MeasuredKindOf(query->Result.Kind) : std::nullopt;
}

std::optional<std::vector<DataFieldSchema>> MeasuredNames::ArgumentsOf(const DataFieldSchema& record,
                                                                       const JsonValue& rule) const
{
    const std::optional<AskedName> asked = NameAskedBy(record, rule);
    if (!asked)
        return std::nullopt;
    if (asked->Catalog == kCandidateMeasureNames)
    {
        const CandidateMeasureDefinition* measure = Candidates.Measures().Get(Candidates.Measures().Find(asked->Name));
        return measure != nullptr ? std::optional(measure->Arguments.Children) : std::nullopt;
    }
    const AuthoredQueryDefinition* query = QueryNamed(asked->Catalog, asked->Name);
    if (query == nullptr)
        return std::nullopt;
    std::vector<DataFieldSchema> constants;
    for (const DataFieldSchema& argument : query->Arguments.Children)
        if (CanBeConstant(UnwrapDataField(argument).Kind))
            constants.push_back(AsConstant(argument));
    return constants;
}
