#include "vocabulary/AuthoredSubjectRows.h"

#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredValueRows.h"

#include <algorithm>
#include <utility>

namespace
{
constexpr std::string_view kArguments = "arguments";

const AuthoredQueryDefinition* QueryOf(const AuthoredSubject& subject)
{
    return subject.Reading != nullptr ? subject.Names.Query(ReadMemberString(*subject.Reading, "query")) : nullptr;
}
} // namespace

void AppendSubjectRows(const std::string& key, std::string label, const AuthoredSubject& subject, PropertyNode& into)
{
    const std::string name = subject.Reading != nullptr ? ReadableName(subject.Offered, *subject.Reading) : std::string();
    into.Children.push_back(OpenChoiceProperty(key, std::move(label), ReadableNamesOf(subject.Offered), name));
    if (const AuthoredQueryDefinition* query = QueryOf(subject))
        AppendAuthoredFieldRows(key + ".arguments", query->Arguments, FindMember(*subject.Reading, kArguments),
                                subject.Names, into);
}

std::optional<JsonValue> EditedSubject(const AuthoredSubject& subject, std::string_view part, std::string_view value)
{
    constexpr std::string_view kArgumentPart = "arguments.";
    if (part.empty())
    {
        const auto chosen = std::ranges::find(subject.Offered, value, &ReadableValue::Name);
        return chosen != subject.Offered.end() ? std::optional(StartingReading(*chosen, subject.Names)) : std::nullopt;
    }
    const AuthoredQueryDefinition* query = QueryOf(subject);
    if (query == nullptr || !part.starts_with(kArgumentPart))
        return std::nullopt;
    JsonValue asked = *subject.Reading;
    return SetAuthoredField(asked, kArguments, query->Arguments, part.substr(kArgumentPart.size()), value, subject.Names)
        ? std::optional(std::move(asked))
        : std::nullopt;
}
