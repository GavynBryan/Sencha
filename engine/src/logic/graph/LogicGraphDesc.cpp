#include <logic/graph/LogicGraphDesc.h>

#include <authored/AuthoredDataRead.h>
#include <core/metadata/DataSchemaFields.h>
#include <core/text/JoinText.h>
#include <logic/graph/LogicGraphShape.h>
#include <logic/graph/LogicVariableType.h>
#include <logic/steps/LogicStepReader.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace
{
constexpr std::array<std::string_view, 9> kExitMembers = { "key",      "to",   "end",  "on_event", "at",
                                                           "anywhere", "with", "when", "as" };
constexpr std::array<std::string_view, 4> kExitEventMembers = { "at", "anywhere", "with", "as" };
constexpr std::array<std::string_view, 3> kStateHoldMembers = { "key", "hold", "arguments" };

DataFieldSchema KeyField(std::string summary)
{
    return MakeDataField(DataFieldKind::StableKey, "key", "Key", std::move(summary));
}

// An element whose other members its reader checks.
DataFieldSchema OpenRecord(std::string label, std::vector<DataFieldSchema> members)
{
    DataFieldSchema record = DataField::Record({}, std::move(label), {}, std::move(members));
    record.OpenMembers = true;
    return record;
}

DataFieldSchema StateField()
{
    return DataField::Record(
        {}, "State", {},
        { KeyField("The name exits, steps, logs and saves know it by."),
          MakeOptionalDataField(DataFieldKind::String, "label", "Label", "What the editor calls it."),
          DataField::Cards("holds", "Holds", OpenRecord("Hold", { KeyField("The name a step waits for it by.") })),
          DataField::Cards("exits", "Exits", OpenRecord("Exit", { KeyField("The name logs know it by.") })),
          DataField::Cards("steps", "Steps",
                           OpenRecord("Step", { KeyField("The name wires and saves know it by.") })) });
}

DataSchema LogicGraphSchema()
{
    DataSchema schema;
    schema.TypeName = std::string(kLogicGraphType);
    schema.DisplayName = "Logic graph";
    schema.Description = "States that hold things, and steps that run in each, wait, and lead to one another.";
    schema.NumbersNameParameters = true;
    DataFieldSchema variable = OpenRecord("Variable", { KeyField("The name its steps read and set it by."),
                                                        LogicVariableTypeField() });
    DataFieldSchema states = DataField::Cards("states", "States", StateField());
    states.Required = true;
    schema.Root = DataField::Record(
        {}, schema.DisplayName, {},
        { MakeOptionalDataField(DataFieldKind::String, "label", "Label", "What the editor calls it."),
          MakeOptionalDataField(DataFieldKind::String, "description", "Description", "What it is for."),
          AuthoredParametersField("parameters", "Settings"),
          AuthoredRecordCards<LogicSlot>("slots", "Slots"),
          DataField::Cards("variables", "Variables", std::move(variable)),
          MakeOptionalDataField(DataFieldKind::String, "start", "Starts in",
                                "The state it starts in; the first, left out."),
          std::move(states) });
    return schema;
}

bool ReadSlots(const JsonValue& data, std::vector<LogicSlot>& out, const AuthoredDescReading& reading)
{
    const JsonValue* slots = data.Find("slots");
    std::string problem;
    if (slots == nullptr || CheckAndReadAuthoredData(*slots, out, problem, "$.slots"))
        return true;
    reading.Errors.push_back(std::move(problem));
    return false;
}

bool ReadVariable(const JsonValue& authored, LogicVariableDesc& out, const AuthoredDescReading& reading)
{
    static constexpr std::array<std::string_view, 5> kMembers = { "key", "type", "choices", "of", "starts" };
    out.Key = AuthoredTextMember(authored, "key");
    const std::string where = std::format("variable '{}'", out.Key);
    const JsonValue* starts = authored.Find("starts");
    return reading.OnlyMembers(authored, kMembers, where) && ReadLogicVariableType(authored, where, out.Field, reading)
        && (starts == nullptr || ReadAuthoredValue(*starts, where, out.Starts.emplace(), reading));
}

bool ReadWhereExitLeads(const JsonValue& authored, const std::string& where, LogicStateExitDesc& out,
                        const AuthoredDescReading& reading)
{
    const JsonValue* end = authored.Find("end");
    if (end != nullptr && (!end->IsBool() || !end->AsBool()))
        return reading.Refuse(where, "'end' is true");
    if ((end == nullptr) == (authored.Find("to") == nullptr))
        return reading.Refuse(where, "leads 'to' a state, or is the 'end'");
    return reading.OptionalName(authored, "to", "a state", where, out.To);
}

bool ReadStateExit(const JsonValue& authored, const std::string& path, LogicStateExitDesc& out,
                   const AuthoredDescReading& reading)
{
    out.Key = AuthoredTextMember(authored, "key");
    const std::string where = std::format("{}exit '{}'", path, out.Key);
    if (!reading.OnlyMembers(authored, kExitMembers, where) || !ReadWhereExitLeads(authored, where, out, reading)
        || !reading.OptionalName(authored, "as", "the event", where, out.As))
        return false;
    if (authored.Find("on_event") != nullptr)
        return ReadHeardEvent(authored, "on_event", where, out.Heard, reading);
    for (const std::string_view member : kExitEventMembers)
        if (authored.Find(member) != nullptr)
            return reading.Refuse(where, std::format("'{}' is about an 'on_event', and it has none", member));
    if (authored.Find("when") == nullptr)
        return reading.Refuse(where, "'on_event' or 'when' says when it is taken");
    return ReadAuthoredConditions(authored, "when", std::format("{} condition", where), out.Heard.When, reading);
}

bool ReadStateHolds(const JsonValue& authored, const std::string& path, LogicStateDesc& out,
                    const AuthoredDescReading& reading)
{
    const JsonValue* holds = authored.Find("holds");
    if (holds == nullptr)
        return true;
    bool ok = true;
    for (const JsonValue& hold : holds->AsArray())
        ok = reading.OnlyMembers(hold, kStateHoldMembers,
                                 std::format("{}{} (held as long as its state)", path, AuthoredTextMember(hold, "key")))
            && ok;
    const std::size_t first = out.Steps.size();
    ok = ok && ReadLogicSteps(holds, path, out.Steps, reading);
    out.Holds = out.Steps.size() - first;
    return ok;
}

bool ReadState(const JsonValue& authored, LogicStateDesc& out, const AuthoredDescReading& reading)
{
    out.Key = AuthoredTextMember(authored, "key");
    const std::string path = out.Key + "/";
    bool ok = ReadLogicSteps(authored.Find("steps"), path, out.Steps, reading);
    ok = ReadStateHolds(authored, path, out, reading) && ok;
    if (const JsonValue* exits = authored.Find("exits"))
        for (const JsonValue& exit : exits->AsArray())
            ok = ReadStateExit(exit, path, out.Exits.emplace_back(), reading) && ok;
    return ok;
}

bool FindStart(const JsonValue& data, LogicGraphDesc& graph, std::vector<std::string>& errors)
{
    if (graph.States.empty())
    {
        errors.push_back("it has no states");
        return false;
    }
    const std::string start = AuthoredTextMember(data, "start");
    if (start.empty())
        return true;
    if (const std::optional<std::size_t> found = FindLogicState(graph, start))
    {
        graph.Start = *found;
        return true;
    }
    errors.push_back(std::format("it starts in state '{}', which it does not have", start));
    return false;
}

DataAssetCompileResult CompileLogicGraphAsset(const JsonValue& data)
{
    DataAssetCompileResult result;
    LogicGraphDesc graph;
    std::vector<std::string> errors;
    if (!ReadLogicGraph(data, {}, graph, errors, &result.Dependencies))
    {
        result.Error = JoinText(errors, "; ");
        result.Dependencies.clear();
        return result;
    }
    result.Value = std::make_shared<const LogicGraphAsset>(
        LogicGraphAsset{ .Graph = std::make_shared<const LogicGraphDesc>(std::move(graph)),
                         .Authored = std::make_shared<const JsonValue>(data) });
    return result;
}
} // namespace

std::optional<std::size_t> FindLogicState(const LogicGraphDesc& graph, std::string_view key)
{
    const auto found = std::ranges::find(graph.States, key, &LogicStateDesc::Key);
    return found != graph.States.end() ? std::optional(static_cast<std::size_t>(found - graph.States.begin()))
                                       : std::nullopt;
}

DataFieldSchema LogicSlotField(const LogicSlot& slot)
{
    DataFieldSchema entity = MakeDataField(DataFieldKind::Entity, slot.Key, slot.Label);
    entity.Reference.ComponentIdentity = slot.Component;
    entity.Required = !slot.Optional;
    if (!slot.Most)
        return entity;
    DataFieldSchema list = DataField::ArrayOf(slot.Key, slot.Label, {}, std::move(entity), !slot.Optional);
    list.MaxElements = static_cast<std::uint32_t>(*slot.Most);
    return list;
}

bool ReadLogicGraph(const JsonValue& data, std::span<const AuthoredParameterValue> given, LogicGraphDesc& out,
                    std::vector<std::string>& errors, std::vector<AssetRef>* dependencies)
{
    out = LogicGraphDesc{};
    AuthoredParameterFill filled;
    if (!CheckAndFillAuthoredParameters(data, LogicGraphSchema(), given, out.Parameters, filled, errors))
        return false;
    std::vector<AssetRef> named;
    const AuthoredDescReading reading{ named, errors };
    bool ok = ReadSlots(filled.Document, out.Slots, reading);
    if (const JsonValue* variables = filled.Document.Find("variables"))
        for (const JsonValue& variable : variables->AsArray())
            ok = ReadVariable(variable, out.Variables.emplace_back(), reading) && ok;
    for (const JsonValue& state : filled.Document.Find("states")->AsArray())
        ok = ReadState(state, out.States.emplace_back(), reading) && ok;
    ok = FindStart(filled.Document, out, errors) && ok;
    if (ok)
        ok = MeasureLogicGraph(out, {}, errors).has_value();
    if (ok && dependencies != nullptr)
        *dependencies = std::move(named);
    return ok;
}

void RegisterLogicGraphData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (!types.Register({ std::string(kLogicGraphType), kLogicGraphVersion, &CompileLogicGraphAsset }))
        return;
    if (!schemas.Register(LogicGraphSchema()))
        (void)types.Unregister(kLogicGraphType);
}
