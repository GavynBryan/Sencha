#include "authoring/AbilityWords.h"

#include "json/JsonObjectEdit.h"
#include "vocabulary/AuthoredWords.h"

#include <abilities/AbilityDefinitionData.h>

#include <format>
#include <optional>

namespace
{
std::string WordsForLocal(const AuthoredWording& wording, const JsonValue& local)
{
    return WordsForNamed(wording, "locals", local.IsString() ? local.AsString() : std::string());
}

std::string WordsForCarried(const AuthoredWording&, const JsonValue&, const JsonValue& tags)
{
    return WordsForTagsHad(tags);
}

std::string WordsForAttribute(const AuthoredWording& wording, const JsonValue&, const JsonValue& attribute)
{
    return std::format("{} {}", ReadMemberString(attribute, "name"), WordsForComparisons(wording, attribute));
}

std::string WordsForLocalCompared(const AuthoredWording& wording, const JsonValue&, const JsonValue& local)
{
    return std::format("{} {}", WordsForNamed(wording, "locals", ReadMemberString(local, "of")),
                       WordsForComparisons(wording, local));
}

std::string WordsForStruck(const AuthoredWording& wording, const JsonValue&, const JsonValue& hit)
{
    return WordsForLocal(wording, hit) + " struck";
}

std::string WordsForLost(const AuthoredWording& wording, const JsonValue&, const JsonValue& hit)
{
    return WordsForLocal(wording, hit) + " lost";
}

std::string WordsForEntityOf(const AuthoredWording& wording, const JsonValue&, const JsonValue& entity)
{
    const JsonValue* of = FindMember(entity, "of");
    return WordsForEntityHaving(wording, of != nullptr ? *of : JsonValue(), entity);
}

std::string WordsForPhaseTicks(const AuthoredWording& wording, const JsonValue&, const JsonValue& ticks)
{
    return "phase ticks " + WordsForComparisons(wording, ticks);
}

std::string WordsForPulse(const AuthoredWording& wording, const JsonValue&, const JsonValue& pulse)
{
    return "pulse " + WordsForComparisons(wording, pulse);
}

std::string WordsForInput(const AuthoredWording&, const JsonValue&, const JsonValue& input)
{
    return input.IsString() && input.AsString() == "held" ? "input held" : "input not held";
}

std::string WordsForAsked(const AuthoredWording& wording, const JsonValue&, const JsonValue& query)
{
    const std::string asked = WordsForQuery(wording, ReadMemberString(query, "name"), FindMember(query, "arguments"));
    const std::string compared = WordsForComparisons(wording, query);
    return compared.empty() ? asked : std::format("{} {}", asked, compared);
}

std::string WordsForComparing(const AuthoredWording& wording, const JsonValue&, const JsonValue& compared)
{
    const JsonValue* of = FindMember(compared, "of");
    return std::format("{} {}", WordsForValue(wording, of != nullptr ? *of : JsonValue()),
                       WordsForComparisons(wording, compared));
}

// Those only an ability has, or writes in its own way.
constexpr AuthoredConditionWords kAbilityConditions[] = {
    { "tags", WordsForCarried },
    { "attribute", WordsForAttribute },
    { "local", WordsForLocalCompared },
    { "hit", WordsForStruck },
    { "target_lost", WordsForLost },
    { "entity", WordsForEntityOf },
    { "phase_ticks", WordsForPhaseTicks },
    { "pulse", WordsForPulse },
    { "input", WordsForInput },
    { "query", WordsForAsked },
    { "compare", WordsForComparing },
};

std::string WordsForCue(const AuthoredWording& wording, const JsonValue& op)
{
    std::string cue = std::format("Cue {}", ReadMemberString(op, "cue"));
    const JsonValue* at = FindMember(op, "at");
    if (at != nullptr)
        cue += std::format(" at {}", WordsForValue(wording, *at));
    if (const std::string targets = ReadMemberString(op, "targets"); !targets.empty())
        cue += std::format(" {} each of {}", at != nullptr ? "for" : "at", WordsForNamed(wording, "locals", targets));
    return cue;
}

AuthoredWording WordingOf(const JsonValue& data, const AuthoringNames& names)
{
    return { .Names = names, .Definition = &data, .Conditions = kAbilityConditions };
}
} // namespace

std::string AbilityConditionWords(const JsonValue& data, const JsonValue& condition, const AuthoringNames& names)
{
    return WordsForCondition(WordingOf(data, names), condition);
}

std::string AbilityOpWords(const JsonValue& data, const JsonValue& op, const AuthoringNames& names)
{
    const AuthoredWording wording = WordingOf(data, names);
    const JsonValue* arguments = FindMember(op, "arguments");
    const std::optional<AbilityOpKind> kind = AbilityOpKindOf(op);
    if (kind == AbilityOpKind::Lease)
        return WordsForVerb(wording, ReadMemberString(op, "lease"), arguments);
    if (kind == AbilityOpKind::Invoke)
        return WordsForVerb(wording, ReadMemberString(op, "verb"), arguments);
    if (kind == AbilityOpKind::Query)
        return std::format("{} = {}", WordsForNamed(wording, "locals", ReadMemberString(op, "into")),
                           WordsForQuery(wording, ReadMemberString(op, "query"), arguments));
    if (kind == AbilityOpKind::Set)
    {
        const JsonValue* from = FindMember(op, "from");
        return std::format("{} = {}", WordsForNamed(wording, "locals", ReadMemberString(op, "local")),
                           WordsForValue(wording, from != nullptr ? *from : JsonValue()));
    }
    if (kind == AbilityOpKind::Cue)
        return WordsForCue(wording, op);
    return ReadMemberString(op, "op");
}

std::string AbilityUnplacedCueWords(const JsonValue& data, const JsonValue& cue, const AuthoringNames& names)
{
    const std::string targets = ReadMemberString(cue, "targets");
    return targets.empty() ? std::string("On the actor, with no point of its own")
                           : std::format("At each of {}", WordsForNamed(WordingOf(data, names), "locals", targets));
}
