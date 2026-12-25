#include <authored/AuthoredValueDesc.h>

#include <authored/VerbBindingData.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace
{
constexpr std::array<std::string_view, 5> kConstantMembers = { "const", "tag", "data", "asset", "entity" };
constexpr std::array<std::string_view, 2> kModifiers = { "frame", "scale" };

struct NameForm
{
    std::string_view Member;
    AuthoredNameKind Kind;
    std::string_view Noun;
};

constexpr std::array<NameForm, 4> kNameForms = { {
    { "port", AuthoredNameKind::Port, "a port" },
    { "slot", AuthoredNameKind::Slot, "a slot" },
    { "variable", AuthoredNameKind::Variable, "a variable" },
    { "result", AuthoredNameKind::Result, "an earlier command's result" },
} };

const NameForm* NameFormOf(const JsonValue& authored)
{
    const auto found = std::ranges::find_if(
        kNameForms, [&](const NameForm& form) { return authored.Find(form.Member) != nullptr; });
    return found != kNameForms.end() ? &*found : nullptr;
}

// Notes the slot, for whoever has to find what is in it.
bool ReadNameOf(const JsonValue& authored, const NameForm& form, std::string_view where, AuthoredNameDesc& out,
                const AuthoredDescReading& reading)
{
    out.Kind = form.Kind;
    if (!reading.Name(authored, form.Member, form.Noun, where, out.Name))
        return false;
    if (form.Kind == AuthoredNameKind::Slot && reading.Slots != nullptr
        && std::ranges::find(*reading.Slots, out.Name) == reading.Slots->end())
        reading.Slots->push_back(out.Name);
    return true;
}

// The port of that name, or {port}, {slot}, {variable} or {result}.
bool ReadFrame(const JsonValue& authored, std::string_view where, AuthoredNameDesc& out,
               const AuthoredDescReading& reading)
{
    if (authored.IsString() && !authored.AsString().empty())
    {
        out = { AuthoredNameKind::Port, authored.AsString() };
        return true;
    }
    const NameForm* form = authored.IsObject() ? NameFormOf(authored) : nullptr;
    if (form == nullptr)
        return reading.Refuse(where, "'frame' names an entity port");
    return reading.OnlyMembers(authored, { &form->Member, 1 }, where)
        && ReadNameOf(authored, *form, where, out, reading);
}

bool ReadModifiers(const JsonValue& authored, std::string_view where, AuthoredValueDesc& out,
                   const AuthoredDescReading& reading)
{
    if (const JsonValue* frame = authored.Find("frame"))
        if (!ReadFrame(*frame, where, out.Frame.emplace(), reading))
            return false;
    if (const JsonValue* scale = authored.Find("scale"))
    {
        if (!scale->IsNumber())
            return reading.Refuse(where, "'scale' is a number");
        out.Scale = scale->AsNumber();
    }
    return true;
}

bool ReadNamed(const JsonValue& authored, const NameForm& form, std::string_view where, AuthoredValueDesc& out,
               const AuthoredDescReading& reading)
{
    out.Form = AuthoredValueForm::Named;
    return reading.OnlyMembers(authored, std::array{ form.Member, std::string_view("member") }, kModifiers, where)
        && ReadNameOf(authored, form, where, out.Named, reading)
        && reading.OptionalName(authored, "member", "a member of the answer", where, out.Member);
}

bool ReadQuery(const JsonValue& authored, std::string_view where, AuthoredValueDesc& out,
               const AuthoredDescReading& reading)
{
    static constexpr std::array<std::string_view, 3> kMembers = { "query", "arguments", "member" };
    out.Form = AuthoredValueForm::Query;
    return reading.OnlyMembers(authored, kMembers, kModifiers, where)
        && reading.Name(authored, "query", "a query", where, out.Query)
        && reading.OptionalName(authored, "member", "a member of the answer", where, out.Member)
        && ReadAuthoredArguments(authored, "arguments", std::format("{} '{}'", where, out.Query), out.Arguments,
                                 reading);
}

bool ReadConstant(const JsonValue& authored, std::string_view where, AuthoredValueDesc& out,
                  const AuthoredDescReading& reading)
{
    out.Form = AuthoredValueForm::Constant;
    if (!reading.OnlyMembers(authored, kConstantMembers, kModifiers, where))
        return false;
    std::string error;
    if (!ParseVerbBindingArgument(where, "value", authored, out.Constant, reading.Dependencies, error))
    {
        reading.Errors.push_back(std::move(error));
        return false;
    }
    return out.Constant.Source != VerbArgumentSource::Input
        || reading.Refuse(where, "a sequence reads a {port}, not an {input}");
}
} // namespace

AuthoredValueDesc NamedValueDesc(AuthoredNameKind kind, std::string name)
{
    AuthoredValueDesc value;
    value.Form = AuthoredValueForm::Named;
    value.Named = { kind, std::move(name) };
    return value;
}

bool ReadAuthoredValue(const JsonValue& authored, std::string_view where, AuthoredValueDesc& out,
                       const AuthoredDescReading& reading)
{
    if (authored.IsNumber() || authored.IsBool())
    {
        out.Form = AuthoredValueForm::Constant;
        out.Constant.Source = VerbArgumentSource::Literal;
        out.Constant.Literal = authored;
        return true;
    }
    if (!authored.IsObject())
        return reading.Refuse(where, "a value is a number, a bool, or one of {const}, {tag}, {data}, {asset}, "
                                     "{entity}, {port}, {slot}, {variable}, {result}, {query}");
    if (!ReadModifiers(authored, where, out, reading))
        return false;
    if (const NameForm* form = NameFormOf(authored))
        return ReadNamed(authored, *form, where, out, reading);
    if (authored.Find("query") != nullptr)
        return ReadQuery(authored, where, out, reading);
    return ReadConstant(authored, where, out, reading);
}

bool ReadAuthoredArguments(const JsonValue& authored, std::string_view member, std::string_view where,
                           std::vector<AuthoredArgumentDesc>& out, const AuthoredDescReading& reading)
{
    const JsonValue* arguments = authored.Find(member);
    if (arguments == nullptr)
        return true;
    if (!arguments->IsObject())
        return reading.Refuse(where, std::format("'{}' is an object", member));
    bool ok = true;
    for (const auto& [key, value] : arguments->AsObject())
    {
        AuthoredArgumentDesc argument;
        argument.Key = key;
        if (ReadAuthoredValue(value, std::format("{} argument '{}'", where, key), argument.Value, reading))
            out.push_back(std::move(argument));
        else
            ok = false;
    }
    return ok;
}
