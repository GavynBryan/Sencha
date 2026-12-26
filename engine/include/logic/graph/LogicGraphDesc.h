#pragma once

#include <assets/data/DataType.h>
#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredParameters.h>
#include <authored/AuthoredValueDesc.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <logic/steps/HeardEvent.h>
#include <logic/steps/LogicStepDesc.h>
#include <logic/steps/LogicStepMember.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class DataAssetTypeRegistry;
class DataSchemaRegistry;

// The `logic.graph` asset as content says it: states, and flows of steps in each.
// World-independent; LogicGraphCompiler resolves it. docs/gameplay/logic-graphs.md.

inline constexpr std::string_view kLogicGraphType = "logic.graph";
inline constexpr std::uint32_t kLogicGraphVersion = 1;

// An entity, or a list of them, that whoever places the graph gives it.
struct SENCHA_RECORD LogicSlot
{
    SENCHA_FIELD("key") SENCHA_LABEL("Key") SENCHA_TOOLTIP("The name its steps read it by.")
    SENCHA_STABLE_KEY
    std::string Key{};

    SENCHA_FIELD("label") SENCHA_LABEL("Label") SENCHA_TOOLTIP("What the editor calls it.") SENCHA_OPTIONAL
    std::string Label{};

    SENCHA_FIELD("component") SENCHA_LABEL("Component")
    SENCHA_TOOLTIP("The identity of a component it should have; the picker offers only what has it.") SENCHA_OPTIONAL
    std::string Component{};

    SENCHA_FIELD("most") SENCHA_LABEL("Most")
    SENCHA_TOOLTIP("The most entities it takes, for a list. Left out, it is one entity.")
    SENCHA_RANGE(1, 16)
    std::optional<std::int32_t> Most{};

    SENCHA_FIELD("optional") SENCHA_LABEL("Optional") SENCHA_TOOLTIP("It may be left empty.") SENCHA_OPTIONAL
    bool Optional = false;

    bool operator==(const LogicSlot&) const = default;
};

// What its steps read a slot as.
[[nodiscard]] DataFieldSchema LogicSlotField(const LogicSlot& slot);

// What a running graph keeps under a name, across its states.
struct LogicVariableDesc
{
    std::string Key;
    DataFieldSchema Field;
    // Read when the graph starts, from its slots and nothing else. Without one it has no value until it is set.
    std::optional<AuthoredValueDesc> Starts;
};

// A way out of a state: taken once its event has been heard, when it names one, and its conditions hold.
struct LogicStateExitDesc
{
    std::string Key;
    // The state it leads to; empty ends the graph.
    std::string To;
    // Its event is empty for an exit that asks only its conditions.
    HeardEventDesc Heard;
    // What its conditions call the event.
    std::string As;
};

// What an exit is written with beside its key.
[[nodiscard]] std::span<const LogicStepMember> LogicStateExitMembers();
// How one reads, over those members: AuthoredPhrase.h.
[[nodiscard]] std::string_view LogicStateExitPhrase(const JsonValue& exit);

struct LogicStateDesc
{
    std::string Key;
    std::vector<LogicStateExitDesc> Exits;
    // Its flows' steps, then what the state itself holds.
    std::vector<LogicStepDesc> Steps;
    std::size_t Holds = 0;

    [[nodiscard]] std::size_t FlowSteps() const { return Steps.size() - Holds; }
};

struct LogicGraphDesc
{
    std::vector<AuthoredParameter> Parameters;
    std::vector<LogicSlot> Slots;
    std::vector<LogicVariableDesc> Variables;
    std::vector<LogicStateDesc> States;
    // Which state it starts in.
    std::size_t Start = 0;
    // Every asset it names.
    std::vector<AssetRef> Dependencies;
};

[[nodiscard]] std::optional<std::size_t> FindLogicState(const LogicGraphDesc& graph, std::string_view key);

// The asset: whoever gives it other values reads it again from what was authored.
struct LogicGraphAsset
{
    // With each parameter at its default.
    std::shared_ptr<const LogicGraphDesc> Graph;
    std::shared_ptr<const JsonValue> Authored;
};

// Reads an asset's data and checks its shape, with every graph it runs taken as one
// that takes time; the compiler checks again with those graphs at hand. Collects
// every problem before returning false.
[[nodiscard]] bool ReadLogicGraph(const JsonValue& data, std::span<const AuthoredParameterValue> given,
                                  LogicGraphDesc& out, std::vector<std::string>& errors);

void RegisterLogicGraphData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);

#if !defined(SENCHA_CODEGEN)
#  include <logic/graph/LogicGraphDesc.sencha.h>
#endif
