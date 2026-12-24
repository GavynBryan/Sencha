#include <authored/AuthoredConditionDesc.h>

#include <array>
#include <format>

namespace
{
struct ConditionReading : AuthoredDescReading
{
    std::size_t Depth = 0;
};

bool ReadNested(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
                const ConditionReading& reading);

bool ReadTags(const JsonValue& authored, std::string_view where, GameplayTagQueryNames& out,
              const AuthoredDescReading& reading)
{
    static constexpr std::array<std::string_view, 3> kMembers = { "all", "any", "none" };
    const JsonValue* tags = authored.Find("tags");
    if (tags == nullptr)
        return true;
    if (!tags->IsObject())
        return reading.Refuse(where, "'tags' is {all, any, none}");
    if (!reading.OnlyMembers(*tags, kMembers, std::format("{} 'tags'", where)))
        return false;
    bool ok = reading.Names(tags->Find("all"), std::format("{} tags 'all'", where), out.All);
    ok = reading.Names(tags->Find("any"), std::format("{} tags 'any'", where), out.Any) && ok;
    return reading.Names(tags->Find("none"), std::format("{} tags 'none'", where), out.None) && ok;
}

// What `member` is about: the port of that name, or any value that is not a constant.
bool ReadSubject(const JsonValue& authored, std::string_view member, std::string_view noun, std::string_view where,
                 AuthoredValueDesc& out, const AuthoredDescReading& reading)
{
    const JsonValue& subject = *authored.Find(member);
    if (subject.IsObject())
        return ReadAuthoredValue(subject, where, out, reading);
    out = NamedValueDesc(AuthoredNameKind::Port, {});
    return reading.Name(authored, member, noun, where, out.Named.Name);
}

bool ReadEntity(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
                const ConditionReading& reading)
{
    static constexpr std::array<std::string_view, 3> kMembers = { "entity", "has", "tags" };
    out.Form = AuthoredConditionForm::Entity;
    if (!reading.OnlyMembers(authored, kMembers, where)
        || !ReadSubject(authored, "entity", "an entity port", where, out.Subject, reading))
        return false;
    const bool ok = reading.Names(authored.Find("has"), std::format("{} 'has'", where), out.Components);
    return ReadTags(authored, where, out.Tags, reading) && ok;
}

bool ReadTag(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
             const ConditionReading& reading)
{
    static constexpr std::array<std::string_view, 2> kMembers = { "tag", "tags" };
    out.Form = AuthoredConditionForm::Tag;
    return reading.OnlyMembers(authored, kMembers, where)
        && ReadSubject(authored, "tag", "a gameplay-tag port", where, out.Subject, reading)
        && ReadTags(authored, where, out.Tags, reading);
}

bool ReadGone(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
              const ConditionReading& reading)
{
    static constexpr std::array<std::string_view, 1> kMembers = { "gone" };
    out.Form = AuthoredConditionForm::Gone;
    return reading.OnlyMembers(authored, kMembers, where)
        && ReadSubject(authored, "gone", "an entity port", where, out.Subject, reading);
}

bool ReadExpectation(const JsonValue& authored, std::string_view where, std::optional<ValueBounds>& out,
                     const AuthoredDescReading& reading)
{
    const JsonValue* expect = authored.Find("expect");
    const JsonValue* require = authored.Find("require");
    if (expect != nullptr && require != nullptr)
        return reading.Refuse(where, "'expect' or 'require', not both");
    if (require != nullptr)
        return ReadValueBounds(*require, out.emplace(), where, reading.Errors);
    if (expect == nullptr)
        return true;
    if (!expect->IsBool())
        return reading.Refuse(where, "'expect' is true or false");
    out = ValueBounds::Exactly(expect->AsBool() ? 1.0 : 0.0);
    return true;
}

bool ReadQuery(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
               const ConditionReading& reading)
{
    static constexpr std::array<std::string_view, 4> kMembers = { "query", "arguments", "expect", "require" };
    out.Form = AuthoredConditionForm::Query;
    out.Subject.Form = AuthoredValueForm::Query;
    return reading.OnlyMembers(authored, kMembers, where)
        && reading.Name(authored, "query", "a query", where, out.Subject.Query)
        && ReadExpectation(authored, where, out.Require, reading)
        && ReadAuthoredArguments(authored.Find("arguments"), std::format("{} '{}'", where, out.Subject.Query),
                                 out.Subject.Arguments, reading);
}

bool ReadComparison(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
                    const ConditionReading& reading)
{
    static constexpr std::array<std::string_view, 7> kMembers = { "value", "at_least", "at_most",   "above",
                                                                  "below", "equals",   "not_equals" };
    out.Form = AuthoredConditionForm::Compare;
    if (!reading.OnlyMembers(authored, kMembers, where)
        || !ReadAuthoredValue(*authored.Find("value"), where, out.Subject, reading))
        return false;
    for (const AuthoredCompareName& compare : kAuthoredCompareNames)
    {
        const JsonValue* with = authored.Find(compare.Name);
        if (with == nullptr)
            continue;
        AuthoredComparisonDesc& comparison = out.Comparisons.emplace_back();
        comparison.Compare = compare.Value;
        if (!ReadAuthoredValue(*with, std::format("{} '{}'", where, compare.Name), comparison.With, reading))
            return false;
    }
    return !out.Comparisons.empty()
        || reading.Refuse(where, "a value is compared: at_least, at_most, above, below, equals or not_equals");
}

bool MayNest(const JsonValue& authored, std::string_view member, std::string_view where,
             const ConditionReading& reading)
{
    return reading.OnlyMembers(authored, { &member, 1 }, where)
        && (reading.Depth + 1 < kAuthoredConditionDepth
            || reading.Refuse(where, std::format("conditions nest at most {} deep", kAuthoredConditionDepth)));
}

bool ReadGroup(const JsonValue& authored, std::string_view member, std::string_view where, AuthoredConditionDesc& out,
               const ConditionReading& reading)
{
    if (!MayNest(authored, member, where, reading))
        return false;
    const JsonValue& parts = *authored.Find(member);
    if (!parts.IsArray() || parts.AsArray().empty())
        return reading.Refuse(where, std::format("'{}' is a list of conditions", member));
    ConditionReading deeper = reading;
    ++deeper.Depth;
    bool ok = true;
    for (std::size_t i = 0; i < parts.AsArray().size(); ++i)
        ok = ReadNested(parts.AsArray()[i], std::format("{} '{}' {}", where, member, i + 1),
                        out.Children.emplace_back(), deeper)
            && ok;
    return ok;
}

bool ReadAll(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
             const ConditionReading& reading)
{
    out.Form = AuthoredConditionForm::All;
    return ReadGroup(authored, "all", where, out, reading);
}

bool ReadAny(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
             const ConditionReading& reading)
{
    out.Form = AuthoredConditionForm::Any;
    return ReadGroup(authored, "any", where, out, reading);
}

bool ReadNot(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
             const ConditionReading& reading)
{
    out.Form = AuthoredConditionForm::Not;
    if (!MayNest(authored, "not", where, reading))
        return false;
    ConditionReading deeper = reading;
    ++deeper.Depth;
    return ReadNested(*authored.Find("not"), std::format("{} 'not'", where), out.Children.emplace_back(), deeper);
}

// The member that says which form a condition has, and what reads it.
struct ConditionForm
{
    std::string_view Member;
    bool (*Read)(const JsonValue&, std::string_view, AuthoredConditionDesc&, const ConditionReading&);
};

constexpr std::array<ConditionForm, 8> kConditionForms = { {
    { "entity", ReadEntity },
    { "tag", ReadTag },
    { "gone", ReadGone },
    { "query", ReadQuery },
    { "value", ReadComparison },
    { "all", ReadAll },
    { "any", ReadAny },
    { "not", ReadNot },
} };

bool ReadForm(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
              const ConditionReading& reading)
{
    if (!authored.IsObject())
        return reading.Refuse(where, "a condition is an object");
    for (const ConditionForm& form : kConditionForms)
        if (authored.Find(form.Member) != nullptr)
            return form.Read(authored, where, out, reading);
    return reading.Refuse(where, "a condition is {entity}, {tag}, {gone}, {query}, {value}, {all}, {any} or {not}");
}

bool ReadNested(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
                const ConditionReading& reading)
{
    if (ReadForm(authored, where, out, reading))
        return true;
    // A group stands, with whichever of its parts is unreadable.
    if (out.Children.empty())
    {
        out = AuthoredConditionDesc{};
        out.Form = AuthoredConditionForm::Unreadable;
    }
    return false;
}
} // namespace

bool ReadAuthoredCondition(const JsonValue& authored, std::string_view where, AuthoredConditionDesc& out,
                           const AuthoredDescReading& reading)
{
    return ReadNested(authored, where, out, ConditionReading{ reading });
}

bool ReadAuthoredConditions(const JsonValue& object, std::string_view member, std::string_view where,
                            std::vector<AuthoredConditionDesc>& out, const AuthoredDescReading& reading)
{
    const JsonValue* list = object.Find(member);
    if (list == nullptr)
        return true;
    if (!list->IsArray())
    {
        out.emplace_back().Form = AuthoredConditionForm::Unreadable;
        return reading.Refuse(where, std::format("'{}' is a list", member));
    }
    bool ok = true;
    for (std::size_t i = 0; i < list->AsArray().size(); ++i)
        ok = ReadAuthoredCondition(list->AsArray()[i], std::format("{} {}", where, i + 1), out.emplace_back(), reading)
            && ok;
    return ok;
}
