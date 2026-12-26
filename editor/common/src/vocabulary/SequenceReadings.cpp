#include "vocabulary/SequenceReadings.h"

#include "json/JsonObjectEdit.h"

#include <format>
#include <utility>

namespace
{
std::string ListedName(std::string_view answerer, std::string_view member)
{
    return member.empty() ? std::string(answerer) : std::format("{}: {}", answerer, member);
}

// The whole answer, then each member of a record. `writtenAs` is "query" or "result".
void AppendAnswer(std::string_view writtenAs, std::string_view name, const DataFieldSchema& answer,
                  std::vector<SequenceReading>& into)
{
    const DataFieldSchema& whole = UnwrapDataField(answer);
    const JsonValue value(JsonValue::Object{ { std::string(writtenAs), JsonValue(std::string(name)) } });
    into.push_back({ std::string(name), value, whole });
    if (whole.Kind != DataFieldKind::Record)
        return;
    for (const DataFieldSchema& member : whole.Children)
    {
        JsonValue one = value;
        SetMember(one, "member", JsonValue(member.Key));
        into.push_back({ ListedName(name, member.Key), std::move(one), UnwrapDataField(member) });
    }
}
} // namespace

std::vector<SequenceReading> PortReadings(const VerbSequenceVocabulary& vocabulary)
{
    std::vector<SequenceReading> readings;
    for (const SequencePort& port : vocabulary.Ports)
        readings.push_back({ std::string(port.Name),
                             JsonValue(JsonValue::Object{ { "port", JsonValue(std::string(port.Name)) } }),
                             SequencePortField(port) });
    return readings;
}

std::vector<SequenceReading> QueryReadings(const VerbSequenceVocabulary& vocabulary)
{
    std::vector<SequenceReading> readings;
    if (vocabulary.Queries != nullptr)
        for (const AuthoredQueryId id : vocabulary.Queries->Live())
            AppendAnswer("query", vocabulary.Queries->Get(id)->Name, vocabulary.Queries->Get(id)->Result, readings);
    return readings;
}

std::vector<SequenceReading> ResultReadings(std::span<const NamedSequenceResult> results)
{
    std::vector<SequenceReading> readings;
    for (const NamedSequenceResult& result : results)
        AppendAnswer("result", result.Name, *result.Field, readings);
    return readings;
}

std::string SequenceReadingName(const JsonValue& value)
{
    const std::string member = ReadMemberString(value, "member");
    for (const std::string_view writtenAs : { "port", "query", "result" })
        if (const std::string name = ReadMemberString(value, writtenAs); !name.empty())
            return ListedName(name, member);
    return {};
}

std::vector<std::string_view> SequenceReadingNames(std::span<const SequenceReading> readings)
{
    std::vector<std::string_view> names;
    for (const SequenceReading& reading : readings)
        names.push_back(reading.Name);
    return names;
}
