#include <logic/VerbSequence.h>

#include <authored/VerbBindingData.h>

#include <algorithm>
#include <format>
#include <initializer_list>
#include <string_view>

namespace
{
constexpr std::string_view kConstantKeys[] = { "const", "tag", "data", "asset", "entity" };

bool OnlyMembers(const JsonValue& object, std::initializer_list<std::string_view> allowed, std::string_view where,
                 std::vector<std::string>& errors, bool constant = false)
{
    bool ok = true;
    for (const auto& [key, value] : object.AsObject())
    {
        const bool known = std::ranges::find(allowed, std::string_view(key)) != allowed.end()
            || (constant && std::ranges::find(kConstantKeys, std::string_view(key)) != std::end(kConstantKeys));
        if (!known)
        {
            errors.push_back(std::format("{}: unknown member '{}'", where, key));
            ok = false;
        }
    }
    return ok;
}

std::string TextMember(const JsonValue& object, std::string_view key)
{
    const JsonValue* member = object.Find(key);
    return member != nullptr && member->IsString() ? member->AsString() : std::string();
}

bool ReadArguments(const JsonValue* authored, std::string_view where, std::vector<SequenceArgumentDesc>& out,
                   std::vector<AssetRef>& dependencies, std::vector<std::string>& errors);

bool ReadModifiers(const JsonValue& object, std::string_view where, SequenceValueDesc& out,
                   std::vector<std::string>& errors)
{
    if (const JsonValue* frame = object.Find("frame"))
    {
        if (!frame->IsString() || frame->AsString().empty())
        {
            errors.push_back(std::format("{}: 'frame' names an entity port", where));
            return false;
        }
        out.Frame = frame->AsString();
    }
    if (const JsonValue* scale = object.Find("scale"))
    {
        if (!scale->IsNumber())
        {
            errors.push_back(std::format("{}: 'scale' is a number", where));
            return false;
        }
        out.Scale = scale->AsNumber();
    }
    return true;
}

// Which member of a record a value is; absent, it is the whole answer.
bool ReadMemberName(const JsonValue& authored, std::string_view where, std::string& out,
                    std::vector<std::string>& errors)
{
    out = TextMember(authored, "member");
    const bool named = authored.Find("member") == nullptr || !out.empty();
    if (!named)
        errors.push_back(std::format("{}: 'member' names a member of the answer", where));
    return named;
}

// The name `authored` gives under `member`, which is what says what `authored` is.
bool ReadNameUnder(const JsonValue& authored, std::string_view member, std::string_view noun, std::string_view where,
                   std::string& out, std::vector<std::string>& errors)
{
    out = TextMember(authored, member);
    if (out.empty())
        errors.push_back(std::format("{}: '{}' names {}", where, member, noun));
    return !out.empty();
}

bool ReadPort(const JsonValue& authored, std::string_view where, SequenceValueDesc& out,
              std::vector<std::string>& errors)
{
    out.Source = SequenceValueSource::Port;
    return OnlyMembers(authored, { "port", "frame", "scale" }, where, errors)
        && ReadNameUnder(authored, "port", "a port", where, out.Name, errors);
}

bool ReadResult(const JsonValue& authored, std::string_view where, SequenceValueDesc& out,
                std::vector<std::string>& errors)
{
    out.Source = SequenceValueSource::Result;
    return OnlyMembers(authored, { "result", "member", "frame", "scale" }, where, errors)
        && ReadNameUnder(authored, "result", "an earlier command's result", where, out.Name, errors)
        && ReadMemberName(authored, where, out.Member, errors);
}

bool ReadQuery(const JsonValue& authored, std::string_view where, SequenceValueDesc& out,
               std::vector<AssetRef>& dependencies, std::vector<std::string>& errors)
{
    out.Source = SequenceValueSource::Query;
    return OnlyMembers(authored, { "query", "arguments", "member", "frame", "scale" }, where, errors)
        && ReadNameUnder(authored, "query", "a query", where, out.Name, errors)
        && ReadMemberName(authored, where, out.Member, errors)
        && ReadArguments(authored.Find("arguments"), std::format("{} '{}'", where, out.Name), out.Arguments,
                         dependencies, errors);
}

bool ReadConstant(const JsonValue& authored, std::string_view where, SequenceValueDesc& out,
                  std::vector<AssetRef>& dependencies, std::vector<std::string>& errors)
{
    out.Source = SequenceValueSource::Constant;
    if (!OnlyMembers(authored, { "frame", "scale" }, where, errors, true))
        return false;
    std::string error;
    if (!ParseVerbBindingArgument(where, "value", authored, out.Constant, dependencies, error))
    {
        errors.push_back(std::move(error));
        return false;
    }
    if (out.Constant.Source == VerbArgumentSource::Input)
    {
        errors.push_back(std::format("{}: a sequence reads a {{port}}, not an {{input}}", where));
        return false;
    }
    return true;
}

bool ReadValue(const JsonValue& authored, std::string_view where, SequenceValueDesc& out,
               std::vector<AssetRef>& dependencies, std::vector<std::string>& errors)
{
    if (authored.IsNumber() || authored.IsBool())
    {
        out.Source = SequenceValueSource::Constant;
        out.Constant.Source = VerbArgumentSource::Literal;
        out.Constant.Literal = authored;
        return true;
    }
    if (!authored.IsObject())
    {
        errors.push_back(std::format("{}: a value is a number, a bool, or one of {{const}}, {{tag}}, {{data}}, "
                                     "{{asset}}, {{entity}}, {{port}}, {{query}}, {{result}}",
                                     where));
        return false;
    }
    if (!ReadModifiers(authored, where, out, errors))
        return false;
    if (authored.Find("port") != nullptr)
        return ReadPort(authored, where, out, errors);
    if (authored.Find("result") != nullptr)
        return ReadResult(authored, where, out, errors);
    if (authored.Find("query") != nullptr)
        return ReadQuery(authored, where, out, dependencies, errors);
    return ReadConstant(authored, where, out, dependencies, errors);
}

bool ReadArguments(const JsonValue* authored, std::string_view where, std::vector<SequenceArgumentDesc>& out,
                   std::vector<AssetRef>& dependencies, std::vector<std::string>& errors)
{
    if (authored == nullptr)
        return true;
    if (!authored->IsObject())
    {
        errors.push_back(std::format("{}: 'arguments' is an object", where));
        return false;
    }
    bool ok = true;
    for (const auto& [key, value] : authored->AsObject())
    {
        SequenceArgumentDesc argument;
        argument.Key = key;
        if (ReadValue(value, std::format("{} argument '{}'", where, key), argument.Value, dependencies, errors))
            out.push_back(std::move(argument));
        else
            ok = false;
    }
    return ok;
}

bool ReadNames(const JsonValue* authored, std::string_view where, std::vector<std::string>& out,
               std::vector<std::string>& errors)
{
    if (authored == nullptr)
        return true;
    if (!authored->IsArray())
    {
        errors.push_back(std::format("{}: a list of names", where));
        return false;
    }
    for (const JsonValue& name : authored->AsArray())
    {
        if (!name.IsString() || name.AsString().empty())
        {
            errors.push_back(std::format("{}: a list of names", where));
            return false;
        }
        out.push_back(name.AsString());
    }
    return true;
}

bool ReadTags(const JsonValue& authored, std::string_view where, GameplayTagQueryNames& out,
              std::vector<std::string>& errors)
{
    const JsonValue* tags = authored.Find("tags");
    if (tags == nullptr)
        return true;
    if (!tags->IsObject())
    {
        errors.push_back(std::format("{}: 'tags' is {{all, any, none}}", where));
        return false;
    }
    if (!OnlyMembers(*tags, { "all", "any", "none" }, std::format("{} 'tags'", where), errors))
        return false;
    bool ok = ReadNames(tags->Find("all"), std::format("{} tags 'all'", where), out.All, errors);
    ok = ReadNames(tags->Find("any"), std::format("{} tags 'any'", where), out.Any, errors) && ok;
    return ReadNames(tags->Find("none"), std::format("{} tags 'none'", where), out.None, errors) && ok;
}

struct ConditionReading
{
    std::vector<AssetRef>& Dependencies;
    std::vector<std::string>& Errors;
    std::size_t Depth = 0;
};

bool ReadCondition(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out,
                   ConditionReading reading);

bool ReadEntityCondition(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out,
                         ConditionReading reading)
{
    out.Kind = SequenceConditionKind::Entity;
    if (!OnlyMembers(authored, { "entity", "has", "tags" }, where, reading.Errors)
        || !ReadNameUnder(authored, "entity", "an entity port", where, out.Port, reading.Errors))
        return false;
    const bool ok = ReadNames(authored.Find("has"), std::format("{} 'has'", where), out.Components, reading.Errors);
    return ReadTags(authored, where, out.Tags, reading.Errors) && ok;
}

bool ReadTagCondition(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out,
                      ConditionReading reading)
{
    out.Kind = SequenceConditionKind::Tag;
    return OnlyMembers(authored, { "tag", "tags" }, where, reading.Errors)
        && ReadNameUnder(authored, "tag", "a gameplay-tag port", where, out.Port, reading.Errors)
        && ReadTags(authored, where, out.Tags, reading.Errors);
}

bool ReadExpectation(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out,
                     std::vector<std::string>& errors)
{
    const JsonValue* expect = authored.Find("expect");
    const JsonValue* require = authored.Find("require");
    if (expect != nullptr && require != nullptr)
    {
        errors.push_back(std::format("{}: 'expect' or 'require', not both", where));
        return false;
    }
    out.RequireAuthored = expect != nullptr || require != nullptr;
    if (require != nullptr)
        return (!require->IsObject()
                || OnlyMembers(*require, { "min", "max", "expect" }, std::format("{} 'require'", where), errors))
            && ReadValueBounds(*require, out.Require, where, errors);
    if (expect == nullptr)
        return true;
    if (!expect->IsBool())
    {
        errors.push_back(std::format("{}: 'expect' is true or false", where));
        return false;
    }
    out.Require = ValueBounds::Exactly(expect->AsBool() ? 1.0 : 0.0);
    return true;
}

bool ReadQueryCondition(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out,
                        ConditionReading reading)
{
    out.Kind = SequenceConditionKind::Query;
    return OnlyMembers(authored, { "query", "arguments", "expect", "require" }, where, reading.Errors)
        && ReadNameUnder(authored, "query", "a query", where, out.Query, reading.Errors)
        && ReadExpectation(authored, where, out, reading.Errors)
        && ReadArguments(authored.Find("arguments"), std::format("{} '{}'", where, out.Query), out.Arguments,
                         reading.Dependencies, reading.Errors);
}

bool ReadComparison(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out,
                    ConditionReading reading)
{
    out.Kind = SequenceConditionKind::Compare;
    if (!OnlyMembers(authored, { "value", "at_least", "at_most", "above", "below", "equals", "not_equals" }, where,
                     reading.Errors)
        || !ReadValue(*authored.Find("value"), where, out.Value, reading.Dependencies, reading.Errors))
        return false;
    for (const AuthoredCompareName& compare : kAuthoredCompareNames)
    {
        const JsonValue* with = authored.Find(compare.Name);
        if (with == nullptr)
            continue;
        SequenceComparisonDesc& comparison = out.Comparisons.emplace_back();
        comparison.Compare = compare.Value;
        if (!ReadValue(*with, std::format("{} '{}'", where, compare.Name), comparison.With, reading.Dependencies,
                       reading.Errors))
            return false;
    }
    if (out.Comparisons.empty())
        reading.Errors.push_back(
            std::format("{}: a value is compared: at_least, at_most, above, below, equals or not_equals", where));
    return !out.Comparisons.empty();
}

bool ReadChildren(const JsonValue& authored, std::string_view member, std::string_view where,
                  SequenceConditionDesc& out, ConditionReading reading)
{
    if (!OnlyMembers(authored, { member }, where, reading.Errors))
        return false;
    if (reading.Depth + 1 >= kSequenceConditionDepth)
    {
        reading.Errors.push_back(std::format("{}: conditions nest at most {} deep", where, kSequenceConditionDepth));
        return false;
    }
    ++reading.Depth;
    const JsonValue& body = *authored.Find(member);
    if (out.Kind == SequenceConditionKind::Not)
        return ReadCondition(body, std::format("{} 'not'", where), out.Children.emplace_back(), reading);
    if (!body.IsArray() || body.AsArray().empty())
    {
        reading.Errors.push_back(std::format("{}: '{}' is a list of conditions", where, member));
        return false;
    }
    bool ok = true;
    for (std::size_t i = 0; i < body.AsArray().size(); ++i)
        ok = ReadCondition(body.AsArray()[i], std::format("{} '{}' {}", where, member, i + 1),
                           out.Children.emplace_back(), reading)
            && ok;
    return ok;
}

bool ReadAll(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out, ConditionReading reading)
{
    out.Kind = SequenceConditionKind::All;
    return ReadChildren(authored, "all", where, out, reading);
}

bool ReadAny(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out, ConditionReading reading)
{
    out.Kind = SequenceConditionKind::Any;
    return ReadChildren(authored, "any", where, out, reading);
}

bool ReadNot(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out, ConditionReading reading)
{
    out.Kind = SequenceConditionKind::Not;
    return ReadChildren(authored, "not", where, out, reading);
}

// The member that says which kind of condition an object is, and what reads that kind.
struct ConditionForm
{
    std::string_view Member;
    bool (*Read)(const JsonValue&, std::string_view, SequenceConditionDesc&, ConditionReading);
};

constexpr ConditionForm kConditionForms[] = {
    { "entity", ReadEntityCondition }, { "tag", ReadTagCondition }, { "query", ReadQueryCondition },
    { "value", ReadComparison },       { "all", ReadAll },          { "any", ReadAny },
    { "not", ReadNot },
};

bool ReadConditionForm(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out,
                       ConditionReading reading)
{
    if (!authored.IsObject())
    {
        reading.Errors.push_back(std::format("{}: a condition is an object", where));
        return false;
    }
    for (const ConditionForm& form : kConditionForms)
        if (authored.Find(form.Member) != nullptr)
            return form.Read(authored, where, out, reading);
    reading.Errors.push_back(
        std::format("{}: a condition is {{entity}}, {{tag}}, {{query}}, {{value}}, {{all}}, {{any}} or {{not}}", where));
    return false;
}

bool ReadCondition(const JsonValue& authored, std::string_view where, SequenceConditionDesc& out,
                   ConditionReading reading)
{
    if (ReadConditionForm(authored, where, out, reading))
        return true;
    // A group stands, with whichever of its parts is unreadable.
    if (out.Children.empty())
    {
        out = SequenceConditionDesc{};
        out.Kind = SequenceConditionKind::Unreadable;
    }
    return false;
}

bool ReadConditions(const JsonValue& authored, std::vector<SequenceConditionDesc>& out, ConditionReading reading)
{
    const JsonValue* list = authored.Find("conditions");
    if (list == nullptr)
        return true;
    if (!list->IsArray())
    {
        reading.Errors.push_back("'conditions' is a list");
        out.emplace_back().Kind = SequenceConditionKind::Unreadable;
        return false;
    }
    bool ok = true;
    for (std::size_t i = 0; i < list->AsArray().size(); ++i)
        ok = ReadCondition(list->AsArray()[i], std::format("condition {}", i + 1), out.emplace_back(), reading) && ok;
    return ok;
}

bool ReadFailurePolicy(const JsonValue& authored, std::string_view where, SequenceFailurePolicy& out,
                       std::vector<std::string>& errors)
{
    const JsonValue* policy = authored.Find("on_failure");
    const std::string text = policy == nullptr ? "continue" : TextMember(authored, "on_failure");
    if (text != "continue" && text != "stop")
    {
        errors.push_back(std::format("{}: 'on_failure' is \"continue\" or \"stop\"", where));
        return false;
    }
    out = text == "stop" ? SequenceFailurePolicy::Stop : SequenceFailurePolicy::Continue;
    return true;
}

bool ReadCommand(const JsonValue& authored, std::string_view where, SequenceCommandDesc& out,
                 std::vector<AssetRef>& dependencies, std::vector<std::string>& errors)
{
    // Until it says otherwise: a misspelled "stop" still stops.
    out.OnFailure = SequenceFailurePolicy::Stop;
    if (!authored.IsObject())
    {
        errors.push_back(std::format("{}: a command is an object", where));
        return false;
    }
    if (!OnlyMembers(authored, { "verb", "arguments", "on_failure", "as" }, where, errors)
        || !ReadFailurePolicy(authored, where, out.OnFailure, errors))
        return false;
    out.Verb = TextMember(authored, "verb");
    if (out.Verb.empty())
    {
        errors.push_back(std::format("{}: 'verb' names a verb", where));
        return false;
    }
    if (const JsonValue* as = authored.Find("as"))
    {
        if (!as->IsString() || as->AsString().empty())
        {
            errors.push_back(std::format("{}: 'as' names the verb's result", where));
            return false;
        }
        out.As = as->AsString();
    }
    return ReadArguments(authored.Find("arguments"), std::format("{} '{}'", where, out.Verb), out.Arguments,
                         dependencies, errors);
}

bool ReadCommands(const JsonValue& authored, std::vector<SequenceCommandDesc>& out, std::vector<AssetRef>& dependencies,
                  std::vector<std::string>& errors)
{
    const JsonValue* list = authored.Find("commands");
    if (list == nullptr)
        return true;
    if (!list->IsArray())
    {
        errors.push_back("'commands' is a list");
        return false;
    }
    bool ok = true;
    for (std::size_t i = 0; i < list->AsArray().size(); ++i)
    {
        SequenceCommandDesc& command = out.emplace_back();
        command.Readable = ReadCommand(list->AsArray()[i], std::format("command {}", i + 1), command, dependencies, errors);
        ok = command.Readable && ok;
    }
    return ok;
}
} // namespace

bool ReadVerbSequence(const JsonValue& authored,
                      VerbSequenceDesc& out,
                      std::vector<AssetRef>& dependencies,
                      std::vector<std::string>& errors)
{
    if (!authored.IsObject())
    {
        errors.push_back("a sequence is {\"conditions\": [...], \"commands\": [...]}");
        return false;
    }
    const bool known = OnlyMembers(authored, { "conditions", "commands" }, "sequence", errors);
    bool ok = ReadConditions(authored, out.Conditions, { dependencies, errors }) && known;
    // What is not known may be the conditions, misspelled.
    if (!known)
        out.Conditions.emplace_back().Kind = SequenceConditionKind::Unreadable;
    ok = ReadCommands(authored, out.Commands, dependencies, errors) && ok;
    return ok;
}

DataFieldSchema SequencePortField(const SequencePort& port)
{
    DataFieldSchema field;
    field.Kind = port.Kind;
    field.VectorLength = port.VectorLength;
    field.EnumChoices.assign(port.Choices.begin(), port.Choices.end());
    return field;
}

JsonValue EmptyVerbSequence()
{
    return JsonValue(JsonValue::Object{ { "conditions", JsonValue(JsonValue::Array{}) },
                                        { "commands", JsonValue(JsonValue::Array{}) } });
}
