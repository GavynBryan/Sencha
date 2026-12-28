#include "rehearsal/RehearsalScript.h"

#include "json/JsonObjectEdit.h"

#include <core/json/JsonWholeNumber.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <optional>
#include <utility>

namespace
{
constexpr std::string_view kGraph = "graph";
constexpr std::string_view kTickRate = "tick_rate";
constexpr double kMostTickRate = 1000.0;
constexpr std::string_view kCounts = "counts";
constexpr std::string_view kComponents = "components";
constexpr std::string_view kOwnComponents = "own_components";
constexpr std::string_view kSettings = "settings";
constexpr std::string_view kActs = "acts";
constexpr std::string_view kEnd = "end";

std::optional<std::uint64_t> WholeUpTo(std::uint64_t most, const JsonValue* value)
{
    const std::optional<std::uint64_t> whole = value != nullptr ? JsonWholeNumber<std::uint64_t>(*value) : std::nullopt;
    return whole && *whole <= most ? whole : std::nullopt;
}

JsonValue ActJson(const RehearsalAct& act)
{
    JsonValue::Object json{ { "tick", JsonValue(static_cast<double>(act.Tick)) },
                            { "act", JsonValue(std::string(FindEnumValue(act.Kind)->Name)) } };
    if (!act.Of.empty())
        json.emplace_back("of", JsonValue(act.Of));
    if (act.Given)
        json.emplace_back("given", JsonValue(*act.Given));
    if (!act.With.IsNull())
        json.emplace_back("with", act.With);
    return JsonValue(std::move(json));
}

// Empty, or why it is none.
std::string ReadAct(const JsonValue& json, std::uint64_t end, RehearsalAct& out)
{
    constexpr auto kKinds = EnumSchema<RehearsalActKind>::Values;
    const std::optional<std::uint64_t> tick = WholeUpTo(end, json.Find("tick"));
    if (!tick || *tick == 0)
        return std::format("'tick' is a whole number from 1 to {}, where it ends", end);
    const auto kind = std::ranges::find(kKinds, json.TextOr("act"), &EnumValue<RehearsalActKind>::Name);
    if (kind == kKinds.end())
        return std::format("'{}' is nothing that can be done", json.TextOr("act"));
    out = { .Tick = *tick, .Kind = kind->Value, .Of = std::string(json.TextOr("of")) };
    if (const JsonValue* given = json.Find("given"))
    {
        if (!given->IsString())
            return "'given' is what it is given, as text";
        out.Given = given->AsString();
    }
    if (const JsonValue* with = json.Find("with"))
        out.With = *with;
    const bool isOfHolds = out.Kind == RehearsalActKind::Completes || out.Kind == RehearsalActKind::Fails;
    if (isOfHolds && !out.With.IsNull() && JsonWholeNumber<std::uint32_t>(out.With).value_or(0) == 0)
        return "'with' says which of what it holds, from 1";
    return out.Of.empty() && out.Kind != RehearsalActKind::Does ? "'of' names a verb or a query" : "";
}

void ReadCounts(const JsonValue& json, RehearsalScript& out, std::vector<std::string>& problems)
{
    if (!json.IsObject())
    {
        problems.emplace_back("'counts' is an object");
        return;
    }
    for (const auto& [slot, count] : json.AsObject())
        if (const std::optional<std::uint64_t> number = WholeUpTo(kEntitySlotMost, &count))
            out.Counts[slot] = static_cast<std::uint32_t>(*number);
        else
            problems.push_back(std::format("'counts' says how many '{}' has: up to {}", slot, kEntitySlotMost));
}

void ReadComponentNames(const JsonValue& json, std::string_view of, std::vector<std::string>& out,
                        std::vector<std::string>& problems)
{
    for (const JsonValue& name : JsonElementsOf(&json))
        if (name.IsString())
            out.push_back(name.AsString());
        else
            problems.push_back(std::format("the components of '{}' are listed by name", of));
}

void ReadComponents(const JsonValue& json, RehearsalScript& out, std::vector<std::string>& problems)
{
    if (!json.IsObject())
    {
        problems.emplace_back("'components' is an object");
        return;
    }
    for (const auto& [slot, names] : json.AsObject())
        ReadComponentNames(names, slot, out.Components[slot], problems);
}

void ReadActs(const JsonValue& json, RehearsalScript& out, std::vector<std::string>& problems)
{
    if (!json.IsArray())
    {
        problems.emplace_back("'acts' is a list");
        return;
    }
    for (const JsonValue& entry : json.AsArray())
    {
        RehearsalAct act;
        if (const std::string problem = ReadAct(entry, out.End, act); !problem.empty())
            problems.push_back(std::format("act {}: {}", out.Acts.size() + 1, problem));
        out.Acts.push_back(std::move(act));
    }
    std::ranges::stable_sort(out.Acts, {}, &RehearsalAct::Tick);
}
} // namespace

std::uint32_t RehearsedCountOf(const LogicSlot& slot, const RehearsalScript& script)
{
    const std::uint32_t most = slot.Most ? static_cast<std::uint32_t>(*slot.Most) : 1;
    const std::uint32_t least = slot.Optional ? 0 : 1;
    const auto asked = script.Counts.find(slot.Key);
    return std::clamp(asked != script.Counts.end() ? asked->second : std::min(most, 2u), least, most);
}

JsonValue RehearsalScriptJson(const RehearsalScript& script)
{
    JsonValue::Object json{ { std::string(kGraph), JsonValue(script.Graph) },
                            { std::string(kTickRate), JsonValue(script.TickRate) } };
    if (!script.Counts.empty())
    {
        JsonValue::Object counts;
        for (const auto& [slot, count] : script.Counts)
            counts.emplace_back(slot, JsonValue(static_cast<double>(count)));
        json.emplace_back(kCounts, JsonValue(std::move(counts)));
    }
    if (!script.Components.empty())
    {
        JsonValue::Object components;
        for (const auto& [slot, names] : script.Components)
            components.emplace_back(slot, JsonValue(JsonValue::Array(names.begin(), names.end())));
        json.emplace_back(kComponents, JsonValue(std::move(components)));
    }
    if (!script.OwnComponents.empty())
        json.emplace_back(kOwnComponents, JsonValue(JsonValue::Array(script.OwnComponents.begin(), script.OwnComponents.end())));
    if (!script.Settings.IsNull())
        json.emplace_back(kSettings, script.Settings);
    json.emplace_back(kEnd, JsonValue(static_cast<double>(script.End)));
    JsonValue::Array acts;
    std::ranges::transform(script.Acts, std::back_inserter(acts), ActJson);
    json.emplace_back(kActs, JsonValue(std::move(acts)));
    return JsonValue(std::move(json));
}

bool ReadRehearsalScript(const JsonValue& json, RehearsalScript& out, std::vector<std::string>& problems)
{
    const std::size_t before = problems.size();
    out = { .Graph = std::string(json.TextOr(kGraph)) };
    if (out.Graph.empty())
        problems.emplace_back("'graph' names the graph that is rehearsed");
    if (const JsonValue* rate = json.Find(kTickRate))
        out.TickRate = rate->IsNumber() ? rate->AsNumber() : 0.0;
    if (!(out.TickRate > 0.0 && out.TickRate <= kMostTickRate))
        problems.push_back(std::format("'tick_rate' is a number of ticks a second, up to {}", kMostTickRate));
    if (const std::optional<std::uint64_t> end = WholeUpTo(kLongestRehearsal, json.Find(kEnd)))
        out.End = *end;
    else
        problems.push_back(std::format("'end' is a whole number up to {}", kLongestRehearsal));
    if (const JsonValue* components = json.Find(kComponents))
        ReadComponents(*components, out, problems);
    if (const JsonValue* own = json.Find(kOwnComponents))
        ReadComponentNames(*own, kRehearsedSelf, out.OwnComponents, problems);
    if (const JsonValue* counts = json.Find(kCounts))
        ReadCounts(*counts, out, problems);
    if (const JsonValue* settings = json.Find(kSettings))
        out.Settings = *settings;
    if (const JsonValue* acts = json.Find(kActs))
        ReadActs(*acts, out, problems);
    return problems.size() == before;
}
