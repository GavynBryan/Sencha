#include "vocabulary/AuthoredWords.h"

#include "data/DataDocument.h"
#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"
#include "text/PathLeaf.h"
#include "vocabulary/AuthoredConstantText.h"

#include <authored/AuthoredComparison.h>
#include <authored/AuthoredPhrase.h>
#include <core/text/JoinText.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace
{
constexpr std::string_view kNothing = "\xE2\x80\xA6";

// In the order of kAuthoredCompareNames.
constexpr std::array<std::string_view, kAuthoredCompareNames.size()> kCompareSymbols{
    "\xE2\x89\xA5", "\xE2\x89\xA4", ">", "<", "=", "\xE2\x89\xA0",
};

// Something a value reads by name, and the list of the definition that says what it is called.
struct NamedReading
{
    std::string_view Member;
    std::string_view List;
};
constexpr std::array<NamedReading, 6> kNamedReadings{ {
    { "port", {} },
    { "slot", "slots" },
    { "variable", "variables" },
    { "local", "locals" },
    { "param", "parameters" },
    { "result", {} },
} };

std::string WithoutExtension(std::string_view path)
{
    const std::string_view leaf = PathLeaf(path);
    return std::string(leaf.substr(0, leaf.find('.')));
}

std::string WordsForConstant(const JsonValue& value, const DataFieldSchema& field)
{
    if (FindMember(value, "entity") != nullptr)
        return "a placed entity";
    for (const std::string_view named : { "data", "asset" })
        if (const std::string path = ReadMemberString(value, named); !path.empty())
            return WithoutExtension(path);
    std::string text = AuthoredConstantText(value);
    if (text.empty())
        return std::string(kNothing);
    const DataFieldSchema& of = UnwrapDataField(field);
    const auto choice = std::ranges::find(of.EnumChoices, text, &DataEnumChoice::Value);
    if (choice != of.EnumChoices.end() && !choice->DisplayName.empty())
        return choice->DisplayName;
    if (IsNumberKind(of.Kind) && !field.Units.empty())
        text += " " + field.Units;
    return text;
}

std::string WordsForReading(const AuthoredWording& wording, const JsonValue& value, const DataFieldSchema& field)
{
    if (value.IsString())
        return value.AsString().empty() ? std::string(kNothing) : value.AsString();
    const auto named = std::ranges::find_if(kNamedReadings, [&](const NamedReading& reading) {
        return FindMember(value, reading.Member) != nullptr;
    });
    const std::string query = ReadMemberString(value, "query");
    if (named == kNamedReadings.end() && query.empty())
        return WordsForConstant(value, field);
    std::string text = query.empty() ? WordsForNamed(wording, named->List, ReadMemberString(value, named->Member))
                                     : WordsForQuery(wording, query, FindMember(value, "arguments"));
    for (const std::string_view part : { "member", "field" })
        if (const std::string of = ReadMemberString(value, part); !of.empty())
            text += std::format("'s {}", of);
    return text;
}

// How tags are asked about: of an entity that has them, or of a tag that is one of them.
struct TagClause
{
    std::string_view Member;
    std::string_view Has;
    std::string_view Is;
};
constexpr std::array<TagClause, 5> kTagClauses{ {
    { "all", "has ", "is " },
    { "all_params", "has ", "is " },
    { "any", "has any of ", "is any of " },
    { "none", "has no ", "is not " },
    { "none_params", "has no ", "is not " },
} };

std::string WordsForTags(const JsonValue& query, std::string_view TagClause::*lead)
{
    std::vector<std::string> clauses;
    for (const TagClause& clause : kTagClauses)
        if (const std::string names = ReadMemberNames(query, clause.Member); !names.empty())
            clauses.push_back(std::format("{}{}", clause.*lead, names));
    return clauses.empty() ? std::string(kNothing) : JoinText(clauses, " and ");
}

std::string WordsForEntity(const AuthoredWording& wording, const JsonValue& condition, const JsonValue& entity)
{
    return WordsForEntityHaving(wording, entity, condition);
}

std::string WordsForTag(const AuthoredWording& wording, const JsonValue& condition, const JsonValue& tag)
{
    const JsonValue* tags = FindMember(condition, "tags");
    return std::format("{} {}", WordsForValue(wording, tag),
                       tags != nullptr ? WordsForTags(*tags, &TagClause::Is) : std::string(kNothing));
}

std::string WordsForGone(const AuthoredWording& wording, const JsonValue&, const JsonValue& entity)
{
    return WordsForValue(wording, entity) + " is gone";
}

// Of what is `measured`, in its units.
std::string WordsForBounds(const AuthoredWording& wording, const JsonValue& require, const DataFieldSchema& measured)
{
    std::vector<std::string> bounds;
    for (const auto& [member, symbol] : { std::pair{ "min", kCompareSymbols[0] }, std::pair{ "max", kCompareSymbols[1] } })
        if (const JsonValue* bound = FindMember(require, member))
            bounds.push_back(std::format("{} {}", symbol, WordsForValue(wording, *bound, measured)));
    return JoinText(bounds, ", ");
}

std::string WordsForAnswer(const AuthoredWording& wording, const JsonValue& condition, const JsonValue& query)
{
    const std::string name = query.IsString() ? query.AsString() : std::string();
    const std::string asked = WordsForQuery(wording, name, FindMember(condition, "arguments"));
    const JsonValue* expect = FindMember(condition, "expect");
    if (expect != nullptr && expect->IsBool() && !expect->AsBool())
        return std::format("not ({})", asked);
    const JsonValue* require = FindMember(condition, "require");
    if (require == nullptr)
        return asked;
    const AuthoredQueryDefinition* known = wording.Names.Query(name);
    const DataFieldSchema measured = known != nullptr ? known->Result : DataFieldSchema{};
    return std::format("{} {}", asked, WordsForBounds(wording, *require, measured));
}

std::string WordsForCompared(const AuthoredWording& wording, const JsonValue& condition, const JsonValue& value)
{
    return std::format("{} {}", WordsForValue(wording, value), WordsForComparisons(wording, condition));
}

std::string WordsForGroup(const AuthoredWording& wording, const JsonValue& conditions, std::string_view between)
{
    const std::string text = WordsForConditions(wording, &conditions, between);
    return JsonElementsOf(&conditions).size() > 1 ? std::format("({})", text) : text;
}

std::string WordsForAll(const AuthoredWording& wording, const JsonValue&, const JsonValue& conditions)
{
    return WordsForGroup(wording, conditions, " and ");
}

std::string WordsForAny(const AuthoredWording& wording, const JsonValue&, const JsonValue& conditions)
{
    return WordsForGroup(wording, conditions, " or ");
}

std::string WordsForNot(const AuthoredWording& wording, const JsonValue&, const JsonValue& negated)
{
    return std::format("not ({})", WordsForCondition(wording, negated));
}

// Those every authored logic has.
constexpr std::array<AuthoredConditionWords, 8> kConditions{ {
    { "entity", WordsForEntity },
    { "tag", WordsForTag },
    { "gone", WordsForGone },
    { "query", WordsForAnswer },
    { "value", WordsForCompared },
    { "all", WordsForAll },
    { "any", WordsForAny },
    { "not", WordsForNot },
} };

struct SaidCall
{
    std::string_view Name;
    std::string_view Title;
    std::string_view Phrase;
    const DataFieldSchema& Takes;
    const JsonValue* Given = nullptr;
};

std::optional<std::string> WordsForArgument(const AuthoredWording& wording, const SaidCall& call, std::string_view name,
                                            AuthoredPhrasePlace place)
{
    const auto field = std::ranges::find(call.Takes.Children, name, &DataFieldSchema::Key);
    if (field == call.Takes.Children.end())
        return std::nullopt;
    if (const JsonValue* given = call.Given != nullptr ? FindMember(*call.Given, name) : nullptr)
        return WordsForValue(wording, *given, *field);
    const bool saysDefault =
        place == AuthoredPhrasePlace::Always && !std::holds_alternative<std::monostate>(field->Default);
    return saysDefault ? std::optional(WordsForConstant(CreateDefaultDataValue(*field), *field)) : std::nullopt;
}

std::string WordsWithoutPhrase(const AuthoredWording& wording, const SaidCall& call)
{
    std::vector<std::string> given;
    for (const DataFieldSchema& field : call.Takes.Children)
        if (std::optional<std::string> words = WordsForArgument(wording, call, field.Key, AuthoredPhrasePlace::WhenGiven))
            given.push_back(std::move(*words));
    const std::string_view title = call.Title.empty() ? call.Name : call.Title;
    return given.empty() ? std::string(title) : std::format("{}: {}", title, JoinText(given, ", "));
}

std::string WordsForCall(const AuthoredWording& wording, const SaidCall& call)
{
    if (call.Phrase.empty())
        return WordsWithoutPhrase(wording, call);
    return SayAuthoredPhrase(call.Phrase, [&](std::string_view name, AuthoredPhrasePlace place) {
        return WordsForArgument(wording, call, name, place);
    });
}
} // namespace

std::string WordsForNamed(const AuthoredWording& wording, std::string_view list, std::string_view key)
{
    if (wording.Definition != nullptr && !list.empty())
        for (const JsonValue& each : JsonElementsOf(FindMember(*wording.Definition, list)))
            if (ReadMemberString(each, "key") == key)
                for (const std::string_view called : { "label", "name" })
                    if (std::string words = ReadMemberString(each, called); !words.empty())
                        return words;
    return std::string(key.empty() ? kNothing : key);
}

std::string WordsForValue(const AuthoredWording& wording, const JsonValue& value, const DataFieldSchema& field)
{
    std::string text = WordsForReading(wording, value, field);
    if (const JsonValue* scale = FindMember(value, "scale"); scale != nullptr && scale->IsNumber())
        text = std::format("{} \xC3\x97 {}", NumberText(scale->AsNumber()), text);
    if (const JsonValue* frame = FindMember(value, "frame"))
        text += std::format(" as {} faces", WordsForValue(wording, *frame));
    return text;
}

std::string WordsForTagsHad(const JsonValue& query)
{
    return WordsForTags(query, &TagClause::Has);
}

std::string WordsForEntityHaving(const AuthoredWording& wording, const JsonValue& entity, const JsonValue& asked)
{
    std::vector<std::string> had;
    if (const std::string has = ReadMemberNames(asked, "has"); !has.empty())
        had.push_back("has " + has);
    if (const JsonValue* tags = FindMember(asked, "tags"))
        had.push_back(WordsForTagsHad(*tags));
    return std::format("{} {}", WordsForValue(wording, entity),
                       had.empty() ? std::string("is there") : JoinText(had, " and "));
}

std::string WordsForComparisons(const AuthoredWording& wording, const JsonValue& condition)
{
    std::vector<std::string> made;
    for (std::size_t i = 0; i < kAuthoredCompareNames.size(); ++i)
        if (const JsonValue* with = FindMember(condition, kAuthoredCompareNames[i].Name))
            made.push_back(std::format("{} {}", kCompareSymbols[i], WordsForValue(wording, *with)));
    return JoinText(made, ", ");
}

std::string WordsForCondition(const AuthoredWording& wording, const JsonValue& condition)
{
    const AuthoredConditionWords* form = EntryByMember(wording.Conditions, condition);
    if (form == nullptr)
        form = EntryByMember(kConditions, condition);
    return form != nullptr ? form->Say(wording, condition, *FindMember(condition, form->Member)) : std::string(kNothing);
}

bool IsUnconditional(const JsonValue* conditions)
{
    return conditions == nullptr || (conditions->IsArray() && conditions->AsArray().empty());
}

std::string WordsForConditions(const AuthoredWording& wording, const JsonValue* conditions, std::string_view between)
{
    if (conditions != nullptr && conditions->IsObject())
        return WordsForCondition(wording, *conditions);
    std::vector<std::string> each;
    for (const JsonValue& condition : JsonElementsOf(conditions))
        each.push_back(WordsForCondition(wording, condition));
    return each.empty() ? std::string(kNothing) : JoinText(each, between);
}

std::string WordsForVerb(const AuthoredWording& wording, std::string_view verb, const JsonValue* arguments)
{
    const VerbDefinition* known = wording.Names.Verb(verb);
    if (known == nullptr)
        return std::string(verb.empty() ? kNothing : verb);
    return WordsForCall(wording, { known->Name, known->DisplayName, known->Phrase, known->Arguments, arguments });
}

std::string WordsForQuery(const AuthoredWording& wording, std::string_view query, const JsonValue* arguments)
{
    const AuthoredQueryDefinition* known = wording.Names.Query(query);
    if (known == nullptr)
        return std::string(query.empty() ? kNothing : query);
    return WordsForCall(wording, { known->Name, known->DisplayName, known->Phrase, known->Arguments, arguments });
}

std::string WordsForEvent(const AuthoredWording& wording, std::string_view event, std::string at,
                          const JsonValue* carrying)
{
    const AuthoredEventDefinition* known = wording.Names.Event(event);
    if (known == nullptr)
        return std::string(event.empty() ? kNothing : event);
    const SaidCall call{ known->Name, known->DisplayName, known->Phrase, known->Payload, carrying };
    if (known->Phrase.empty())
        return std::format("{} at {}", WordsWithoutPhrase(wording, call), at);
    return SayAuthoredPhrase(known->Phrase, [&](std::string_view name, AuthoredPhrasePlace place) {
        return name == kAuthoredEventSource ? std::optional(at) : WordsForArgument(wording, call, name, place);
    });
}
