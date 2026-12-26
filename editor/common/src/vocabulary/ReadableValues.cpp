#include "vocabulary/ReadableValues.h"

#include "json/JsonObjectEdit.h"

#include <core/metadata/DataSchemaFields.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace
{
// In the order they are offered.
constexpr std::array<ReadableSourceKind, 7> kSourceKinds{ {
    { .Member = "port", .Label = "Port", .Summary = {}, .Prefix = {} },
    { .Member = "slot", .Label = "Slot", .Summary = "An entity the placement gives.", .Prefix = "Slot " },
    { .Member = "variable", .Label = "Variable", .Summary = "What the graph keeps as it runs.", .Prefix = "Variable " },
    { .Member = "local", .Label = "Local", .Summary = {}, .Prefix = "Local " },
    { .Member = "param", .Label = "Parameter", .Summary = "Set by whoever uses this.", .Prefix = "Parameter " },
    { .Member = "query", .Label = "Query", .Summary = {}, .Prefix = {} },
    { .Member = "result", .Label = "Result of", .Summary = "What an earlier step answered.", .Prefix = "Result of " },
} };

// What a value says besides which thing it reads.
constexpr std::array<std::string_view, 3> kBesideReading = { "frame", "scale", "arguments" };

// In the order of AuthoredNameKind.
constexpr std::array<std::string_view, 4> kNameMembers = { "port", "slot", "variable", "result" };

bool SaysWhatIsRead(std::string_view member)
{
    return std::ranges::find(kBesideReading, member) == kBesideReading.end();
}

// The whole of it, then each member of a record.
void AppendReadable(std::string_view member, std::string_view name, const DataFieldSchema& field,
                    std::vector<ReadableValue>& into)
{
    const DataFieldSchema& whole = UnwrapDataField(field);
    const JsonValue written(JsonValue::Object{ { std::string(member), JsonValue(std::string(name)) } });
    into.push_back({ std::string(name), written, whole });
    if (whole.Kind != DataFieldKind::Record)
        return;
    for (const DataFieldSchema& part : whole.Children)
    {
        JsonValue one = written;
        SetMember(one, "member", JsonValue(part.Key));
        into.push_back({ std::format("{}: {}", name, part.Key), std::move(one), UnwrapDataField(part) });
    }
}
} // namespace

const ReadableSourceKind* FindReadableSourceKind(std::string_view member)
{
    const auto found = std::ranges::find(kSourceKinds, member, &ReadableSourceKind::Member);
    return found != kSourceKinds.end() ? &*found : nullptr;
}

const ReadableSourceKind* ReadableSourceKindOf(const JsonValue* value)
{
    const auto found = std::ranges::find_if(kSourceKinds, [value](const ReadableSourceKind& kind) {
        return value != nullptr && FindMember(*value, kind.Member) != nullptr;
    });
    return found != kSourceKinds.end() ? &*found : nullptr;
}

std::vector<ReadableSource> ReadableNames(std::span<const AuthoredName> names)
{
    std::vector<ReadableSource> sources;
    for (std::size_t kind = 0; kind < kNameMembers.size(); ++kind)
    {
        ReadableSource source{ .Kind = FindReadableSourceKind(kNameMembers[kind]), .Values = {} };
        for (const AuthoredName& name : names)
            if (static_cast<std::size_t>(name.Kind) == kind)
                AppendReadable(kNameMembers[kind], name.Name, name.Field, source.Values);
        if (!source.Values.empty())
            sources.push_back(std::move(source));
    }
    return sources;
}

ReadableSource ReadableParameters(const JsonValue& data)
{
    ReadableSource source{ .Kind = FindReadableSourceKind("param"), .Values = {}, .AnyNumber = true };
    const JsonValue* parameters = FindMember(data, "parameters");
    if (parameters == nullptr || !parameters->IsArray())
        return source;
    for (const JsonValue& parameter : parameters->AsArray())
    {
        const std::string type = ReadMemberString(parameter, "type");
        const DataFieldKind kind = type == "string" ? DataFieldKind::String
                                 : type == "tag"    ? DataFieldKind::GameplayTag
                                                    : DataFieldKind::Float;
        AppendReadable("param", ReadMemberString(parameter, "key"), MakeDataField(kind, {}, {}), source.Values);
    }
    return source;
}

ReadableSource ReadableQueries(const AuthoredQueryRegistry& queries)
{
    ReadableSource source{ .Kind = FindReadableSourceKind("query"), .Values = {} };
    for (const AuthoredQueryId id : queries.Live())
        AppendReadable("query", queries.Get(id)->Name, queries.Get(id)->Result, source.Values);
    return source;
}

JsonValue PortByName(const JsonValue& reading)
{
    const std::string port = ReadMemberString(reading, "port");
    return port.empty() || FindMember(reading, "member") != nullptr ? reading : JsonValue(port);
}

JsonValue ReadingByName(const JsonValue& written)
{
    return written.IsString() ? JsonValue(JsonValue::Object{ { "port", written } }) : written;
}

std::vector<ReadableValue> EveryReadable(std::span<const ReadableSource> sources)
{
    std::vector<ReadableValue> every;
    for (const ReadableSource& source : sources)
        for (const ReadableValue& value : source.Values)
        {
            every.push_back(value);
            every.back().Name.insert(0, source.Kind->Prefix);
        }
    return every;
}

std::vector<ReadableValue> ReadableOfKind(std::span<const ReadableSource> sources, DataFieldKind kind)
{
    std::vector<ReadableValue> of = EveryReadable(sources);
    std::erase_if(of, [kind](const ReadableValue& value) { return value.Field.Kind != kind; });
    return of;
}

const ReadableValue* FindReadable(std::span<const ReadableValue> readable, const JsonValue& value)
{
    if (!value.IsObject())
        return nullptr;
    const auto said = std::ranges::count_if(value.AsObject(), [](const auto& member) {
        return SaysWhatIsRead(member.first);
    });
    const auto found = std::ranges::find_if(readable, [&](const ReadableValue& each) {
        return static_cast<std::size_t>(said) == each.Written.AsObject().size()
            && std::ranges::all_of(each.Written.AsObject(), [&](const auto& member) {
                   return ReadMemberString(value, member.first) == member.second.AsString();
               });
    });
    return found != readable.end() ? &*found : nullptr;
}

std::string ReadableName(std::span<const ReadableValue> readable, const JsonValue& value)
{
    if (const ReadableValue* found = FindReadable(readable, value))
        return found->Name;
    std::string name;
    if (value.IsObject())
        for (const auto& [member, text] : value.AsObject())
            if (SaysWhatIsRead(member) && text.IsString())
                name += (name.empty() ? "" : ": ") + text.AsString();
    return name;
}

std::vector<std::string_view> ReadableNamesOf(std::span<const ReadableValue> readable)
{
    std::vector<std::string_view> names;
    for (const ReadableValue& value : readable)
        names.push_back(value.Name);
    return names;
}
