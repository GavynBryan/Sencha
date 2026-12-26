#include <logic/steps/HeardEvent.h>

#include <authored/AuthoredComparison.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
// The condition that one field of the payload is what `given` says.
bool CompileFieldMatch(const AuthoredArgumentDesc& given, const DataFieldSchema& payload, const std::string& where,
                       std::uint16_t input, AuthoredValueCompiler& values, std::vector<std::uint16_t>& out)
{
    const auto field = std::ranges::find(payload.Children, given.Key, &DataFieldSchema::Key);
    if (field == payload.Children.end())
        return values.Report(where, std::format("the event has no field '{}'", given.Key));
    const std::string named = std::format("{} '{}'", where, given.Key);
    if (const std::string_view refusal = AuthoredComparisonRefusal(*field, AuthoredCompare::Equals, *field);
        !refusal.empty())
        return values.Report(named, refusal);
    CompiledAuthoredCondition condition;
    condition.Subject = CompiledInputValue(input);
    condition.Subject.Member = static_cast<std::int32_t>(field - payload.Children.begin());
    CompiledAuthoredComparison& equal = condition.Comparisons.emplace_back();
    condition.Resolved = values.Value(given.Value, *field, named, equal.With);
    const bool resolved = condition.Resolved;
    out.push_back(values.AddCondition(std::move(condition)));
    return resolved;
}
} // namespace

bool IsHeardAnywhere(const JsonValue& authored)
{
    const JsonValue* anywhere = authored.Find(kHeardAnywhere.Name);
    return anywhere != nullptr && anywhere->IsBool() && anywhere->AsBool();
}

bool ReadHeardEvent(const JsonValue& authored, std::string_view member, std::string_view where, HeardEventDesc& out,
                    const AuthoredDescReading& reading)
{
    if (!reading.Name(authored, member, "a declared event", where, out.Event))
        return false;
    const JsonValue* at = authored.Find("at");
    const JsonValue* anywhere = authored.Find("anywhere");
    if (anywhere != nullptr && !anywhere->IsBool())
        return reading.Refuse(where, "'anywhere' is true or false");
    out.Anywhere = IsHeardAnywhere(authored);
    if (out.Anywhere && at != nullptr)
        return reading.Refuse(where, "'at' or 'anywhere', not both");
    if (at != nullptr && !ReadAuthoredValue(*at, where, out.At.emplace(), reading))
        return false;
    const bool matched = ReadAuthoredArguments(authored, "with", where, out.With, reading);
    return ReadAuthoredConditions(authored, "when", std::format("{} condition", where), out.When, reading) && matched;
}

std::optional<DataFieldSchema> HeardEventPayload(const HeardEventDesc& desc, const AuthoredEventRegistry* events)
{
    const AuthoredEventDefinition* event = events != nullptr ? events->Get(events->Find(desc.Event)) : nullptr;
    return event != nullptr ? std::optional(event->Payload) : std::nullopt;
}

bool CompileHeardEvent(const HeardEventDesc& desc, const std::string& where, std::uint16_t payload,
                       AuthoredValueCompiler& values, const AuthoredEventRegistry* events, CompiledHeardEvent& out)
{
    out.Event = events != nullptr ? events->Resolve(desc.Event) : AuthoredEventHandle{};
    const AuthoredEventDefinition* event = out.Event.IsValid() ? events->Get(out.Event.Slot) : nullptr;
    if (event == nullptr)
        return values.Report(where, std::format("no event '{}'", desc.Event));
    out.Payload = payload;
    out.InstigatorMember = InstigatorMemberOf(*event);
    out.Anywhere = desc.Anywhere;
    // Where and what to listen for is settled before anything is heard.
    values.SetInputReadable(payload, false);
    bool ok = desc.Anywhere
        || values.ValueOfKind(desc.At.value_or(NamedValueDesc(AuthoredNameKind::Port, "self")), DataFieldKind::Entity,
                              "an entity", where, out.At);
    for (const AuthoredArgumentDesc& given : desc.With)
        ok = CompileFieldMatch(given, event->Payload, where, payload, values, out.When) && ok;
    out.Fields = static_cast<std::uint16_t>(out.When.size());
    values.SetInputReadable(payload, true);
    const std::vector<std::uint16_t> conditions = values.EachCondition(desc.When, std::format("{} condition", where));
    out.When.insert(out.When.end(), conditions.begin(), conditions.end());
    return ok;
}
