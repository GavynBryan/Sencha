#include "logic/LogicGraphOutline.h"

#include "data/DataDocumentStore.h"
#include "data/JsonObjectEdit.h"
#include "logic/LogicExitRows.h"
#include "vocabulary/VocabularyCatalog.h"

#include <authored/AuthoredDataRead.h>
#include <logic/graph/LogicGraphCompiler.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/graph/LogicVariableType.h>
#include <logic/steps/LogicStepReader.h>

#include <utility>

namespace
{
const JsonValue::Array& ListIn(const JsonValue& owner, std::string_view member)
{
    static const JsonValue::Array kNone;
    const JsonValue* list = FindMember(owner, member);
    return list != nullptr && list->IsArray() ? list->AsArray() : kNone;
}

template <typename Record>
std::vector<Record> RecordsRead(const JsonValue& data, std::string_view member)
{
    std::vector<Record> records;
    for (const JsonValue& each : ListIn(data, member))
    {
        std::vector<Record> one;
        std::string problem;
        if (CheckAndReadAuthoredData(JsonValue(JsonValue::Array{ each }), one, problem, "$"))
            records.push_back(std::move(one.front()));
    }
    return records;
}

std::vector<AuthoredName> VariablesRead(const JsonValue& data)
{
    std::vector<AuthoredName> names;
    std::vector<AssetRef> assets;
    std::vector<std::string> problems;
    for (const JsonValue& variable : ListIn(data, "variables"))
    {
        AuthoredName name{ .Kind = AuthoredNameKind::Variable, .Name = ReadMemberString(variable, "key"), .Field = {} };
        if (variable.IsObject() && ReadLogicVariableType(variable, {}, name.Field, { assets, problems }))
            names.push_back(std::move(name));
    }
    return names;
}

AuthoringNames NamesFor(const JsonValue& data, const VocabularyCatalog& catalog, std::span<const AuthoredName> names)
{
    AuthoringNames readable = AuthoringNamesOf(catalog.Names(), names);
    readable.Sources.push_back(ReadableParameters(data));
    return readable;
}
} // namespace

LogicGraphLookup LogicGraphsIn(const DataDocumentStore& documents)
{
    return [&documents](std::string_view path) -> std::optional<LogicGraphInterface> {
        const std::optional<JsonValue> data = path.empty() ? std::nullopt : documents.ComposedData(path);
        if (!data || documents.SubtypeOf(path) != kLogicGraphType)
            return std::nullopt;
        LogicGraphDesc graph;
        graph.Slots = RecordsRead<LogicSlot>(*data, "slots");
        graph.Parameters = RecordsRead<AuthoredParameter>(*data, "parameters");
        return LogicGraphInterfaceOf(graph);
    };
}

LogicGraphOutline::LogicGraphOutline(const JsonValue& data, const VocabularyCatalog& catalog, LogicGraphLookup graphs)
    : Graphs(std::move(graphs))
{
    std::vector<AuthoredName> names = LogicGraphNames(RecordsRead<LogicSlot>(data, "slots"));
    Starting = NamesFor(data, catalog, names);
    std::ranges::move(VariablesRead(data), std::back_inserter(names));
    Readable = NamesFor(data, catalog, names);

    // A step is read with each setting at its default, as it is when it runs.
    AuthoredParameterFill filled;
    std::vector<std::string> problems;
    (void)FillAuthoredParameters(data, RecordsRead<AuthoredParameter>(data, "parameters"), {}, filled, problems);
    std::vector<AssetRef> assets;
    const AuthoredDescReading reading{ assets, problems };
    for (const JsonValue& state : ListIn(filled.Document, "states"))
    {
        StateKeys.push_back(ReadMemberString(state, "key"));
        StateSteps& read = StepsOf.emplace_back();
        (void)ReadLogicSteps(FindMember(state, kLogicFlowSteps), {}, read.Steps, reading);
        const std::size_t flow = read.Steps.size();
        (void)ReadLogicSteps(FindMember(state, kLogicStateHolds), {}, read.Steps, reading);
        read.Holds = read.Steps.size() - flow;
    }
}

LogicStepPlace LogicGraphOutline::StepAt(std::size_t state, std::string_view list, std::string key) const
{
    LogicStepPlace place{ .Names = Readable, .Steps = {}, .Key = std::move(key), .Exits = kExitsToSteps,
                          .States = StateKeys, .Graphs = &Graphs, .Holding = list == kLogicStateHolds };
    if (state < StepsOf.size())
    {
        place.Steps = StepsOf[state].Steps;
        place.StateHolds = StepsOf[state].Holds;
    }
    return place;
}
