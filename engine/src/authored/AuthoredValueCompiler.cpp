#include <authored/AuthoredValueCompiler.h>

#include <authored/AuthoredArgumentMatch.h>
#include <authored/AuthoredLiteral.h>
#include <authored/AuthoredSchema.h>

#include <algorithm>
#include <array>
#include <format>

namespace
{
struct NameWords
{
    std::string_view Called;
    std::string_view Missing;
};

// In the order of AuthoredNameKind.
constexpr std::array<NameWords, 4> kNameWords = { {
    { "port", "no port" },
    { "slot", "no slot" },
    { "variable", "no variable" },
    { "result", "no earlier step names a result" },
} };

const NameWords& WordsOf(AuthoredNameKind kind)
{
    return kNameWords[static_cast<std::size_t>(kind)];
}

std::string Described(const AuthoredValueDesc& desc)
{
    if (desc.Form == AuthoredValueForm::Named)
        return std::format("{} '{}'", WordsOf(desc.Named.Kind).Called, desc.Named.Name);
    return std::format("'{}'", desc.Query);
}

std::string MisfitOf(const AuthoredValueDesc& desc)
{
    const std::string_view verb = desc.Form == AuthoredValueForm::Query ? "answers" : "is";
    return std::format("{} {} a different kind than this argument takes", Described(desc), verb);
}

// Makes `out` the member of `whole` that `desc` names, or all of it, and answers its field.
// Null, for the caller to report, when there is no such member.
const DataFieldSchema* SelectMember(const AuthoredValueDesc& desc, const DataFieldSchema& whole,
                                    CompiledAuthoredValue& out)
{
    const DataFieldSchema& produced = UnwrapDataField(whole);
    if (desc.Member.empty())
        return &produced;
    const auto member = std::ranges::find(produced.Children, desc.Member, &DataFieldSchema::Key);
    if (produced.Kind != DataFieldKind::Record || member == produced.Children.end())
        return nullptr;
    out.Member = static_cast<std::int32_t>(member - produced.Children.begin());
    return &*member;
}
} // namespace

bool AuthoredValueCompiler::Report(std::string_view where, std::string_view message)
{
    Diagnostics.push_back(std::format("{}: {}", where, message));
    return false;
}

void AuthoredValueCompiler::SetInputReadable(std::uint16_t input, bool readable)
{
    Readable.resize(Names.size(), true);
    for (std::size_t i = 0; i < Names.size(); ++i)
        if (Names[i].Input == input)
            Readable[i] = readable;
}

const AuthoredName* AuthoredValueCompiler::Find(const AuthoredNameDesc& name, std::string_view where)
{
    for (std::size_t i = 0; i < Names.size(); ++i)
        if (Names[i].Kind == name.Kind && Names[i].Name == name.Name && (i >= Readable.size() || Readable[i]))
            return &Names[i];
    Report(where, std::format("{} '{}'", WordsOf(name.Kind).Missing, name.Name));
    return nullptr;
}

const AuthoredQueryDefinition* AuthoredValueCompiler::FindQuery(const std::string& name, std::string_view where,
                                                                AuthoredQueryHandle& handle)
{
    handle = Env.Queries != nullptr ? Env.Queries->Resolve(name) : AuthoredQueryHandle{};
    const AuthoredQueryDefinition* query = handle.Slot.IsValid() ? Env.Queries->Get(handle.Slot) : nullptr;
    if (query == nullptr)
        Report(where, std::format("no query '{}'", name));
    return query;
}

bool AuthoredValueCompiler::QueryArguments(const AuthoredQueryDefinition& query,
                                           const std::vector<AuthoredArgumentDesc>& given, const std::string& where,
                                           std::vector<CompiledAuthoredValue>& out)
{
    if (QueryDepth == kAuthoredQueryDepth)
        return Report(where,
                      std::format("queries are asked with each other's answers at most {} deep", kAuthoredQueryDepth));
    ++QueryDepth;
    std::vector<std::string_view> names;
    for (const AuthoredArgumentDesc& argument : given)
        names.push_back(argument.Key);
    std::vector<std::string_view> undeclared;
    const std::vector<AuthoredArgumentSlot> slots = MatchAuthoredArguments(query.Arguments, names, undeclared);
    for (const std::string_view name : undeclared)
        Report(where, std::format("'{}' takes no argument '{}'", query.Name, name));
    bool ok = undeclared.empty();
    for (const AuthoredArgumentSlot& slot : slots)
    {
        const DataFieldSchema& field = *slot.Field;
        CompiledAuthoredValue& value = out.emplace_back();
        if (slot.Given)
        {
            ok = Value(given[*slot.Given].Value, field, std::format("{} argument '{}'", where, field.Key), value) && ok;
            continue;
        }
        std::vector<std::string> errors;
        ok = CompileAuthoredDefault(field, where, field.Key, value.Constant, errors) && ok;
        for (const std::string& error : errors)
            Report(where, error);
    }
    --QueryDepth;
    return ok;
}

bool AuthoredValueCompiler::Modifiers(const AuthoredValueDesc& desc, const DataFieldSchema& field,
                                      const std::string& where, CompiledAuthoredValue& out)
{
    if (desc.Frame)
    {
        if (!IsVector3Field(field))
            return Report(where, "only a direction can be given in an entity's frame");
        CompiledAuthoredValue frame;
        if (!ValueOfKind(NamedValueDesc(desc.Frame->Kind, desc.Frame->Name), DataFieldKind::Entity, "an entity", where,
                         frame))
            return false;
        out.Frame = frame.Input;
    }
    if (desc.Scale)
    {
        if (field.Kind != DataFieldKind::Float && field.Kind != DataFieldKind::Vector)
            return Report(where, "only a number or a vector can be scaled");
        out.Scale = static_cast<float>(*desc.Scale);
    }
    return true;
}

std::optional<DataFieldSchema> AuthoredValueCompiler::FromName(const AuthoredValueDesc& desc, const std::string& where,
                                                               CompiledAuthoredValue& out)
{
    const AuthoredName* name = Find(desc.Named, where);
    if (name == nullptr)
        return std::nullopt;
    out.Source = AuthoredValueSource::Input;
    out.Input = name->Input;
    const DataFieldSchema* produced = SelectMember(desc, name->Field, out);
    if (produced == nullptr)
    {
        Report(where, std::format("{} has no member '{}'", Described(desc), desc.Member));
        return std::nullopt;
    }
    return *produced;
}

std::optional<DataFieldSchema> AuthoredValueCompiler::FromQuery(const AuthoredValueDesc& desc, const std::string& where,
                                                                CompiledAuthoredValue& out)
{
    out.Source = AuthoredValueSource::Query;
    const AuthoredQueryDefinition* query = FindQuery(desc.Query, where, out.Query);
    if (query == nullptr)
        return std::nullopt;
    const bool asked = QueryArguments(*query, desc.Arguments, where, out.Arguments);
    const DataFieldSchema* produced = SelectMember(desc, query->Result, out);
    if (produced == nullptr)
        Report(where, std::format("'{}' answers no member '{}'", desc.Query, desc.Member));
    return asked && produced != nullptr ? std::optional(*produced) : std::nullopt;
}

std::optional<DataFieldSchema> AuthoredValueCompiler::Produced(const AuthoredValueDesc& desc, const std::string& where,
                                                               CompiledAuthoredValue& out)
{
    return desc.Form == AuthoredValueForm::Query ? FromQuery(desc, where, out) : FromName(desc, where, out);
}

bool AuthoredValueCompiler::Value(const AuthoredValueDesc& desc, const DataFieldSchema& expected,
                                  const std::string& where, CompiledAuthoredValue& out)
{
    if (!Modifiers(desc, UnwrapDataField(expected), where, out))
        return false;
    if (desc.Form == AuthoredValueForm::Constant)
    {
        std::vector<std::string> errors;
        const bool ok = CompileAuthoredConstant(desc.Constant, expected, Env.Bindings, where, out.Constant, errors);
        for (const std::string& error : errors)
            Report(where, error);
        return ok;
    }
    const std::optional<DataFieldSchema> produced = Produced(desc, where, out);
    return produced && (AuthoredFieldTakes(expected, *produced) || Report(where, MisfitOf(desc)));
}

bool AuthoredValueCompiler::ValueOfKind(const AuthoredValueDesc& desc, DataFieldKind kind, std::string_view noun,
                                        const std::string& where, CompiledAuthoredValue& out)
{
    if (desc.Form == AuthoredValueForm::Constant)
        return Value(desc, MakeDataField(kind, {}, {}), where, out);
    const std::optional<DataFieldSchema> produced = Produced(desc, where, out);
    return produced && Modifiers(desc, *produced, where, out)
        && (produced->Kind == kind || Report(where, std::format("{} is not {}", Described(desc), noun)));
}
