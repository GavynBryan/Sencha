#include "logic/LogicGraphEdits.h"

#include "data/DataArrayEdit.h"
#include "data/FirstFreeKey.h"
#include "data/JsonObjectEdit.h"
#include "logic/LogicExitRows.h"
#include "logic/LogicGraphReferences.h"
#include "logic/LogicOutlets.h"
#include "logic/LogicStepRows.h"

#include <core/json/JsonParser.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kStates = "states";
constexpr std::string_view kKey = "key";
constexpr std::string_view kAnswer = "as";
constexpr std::string_view kLeadsTo = "to";
constexpr std::string_view kEnds = "end";

// What a new element of each list is, and how the rest of the graph names one.
struct GraphList
{
    std::string_view Name;
    // Its key, with a number where that is taken.
    std::string_view FirstKey;
    std::string_view Members;
    LogicReferenceKind NamedAs = LogicReferenceKind::Step;
};

constexpr std::array<GraphList, 7> kLists{ {
    { kStates, "state", R"({"steps": [{"key": "begin", "on_enter": true}]})", LogicReferenceKind::State },
    { "slots", "slot", "{}", LogicReferenceKind::Slot },
    { "variables", "variable", R"({"type": "number"})", LogicReferenceKind::Variable },
    { "parameters", "setting", R"({"default": 0})", LogicReferenceKind::Parameter },
    { kLogicFlowSteps, "step", "{}", LogicReferenceKind::Step },
    { kLogicStateHolds, "hold", "{}", LogicReferenceKind::Step },
    { kLogicStateExits, "exit", R"({"end": true, "when": []})", LogicReferenceKind::Nothing },
} };

const GraphList* ListNamed(std::string_view name)
{
    const auto found = std::ranges::find(kLists, name, &GraphList::Name);
    return found != kLists.end() ? &*found : nullptr;
}

JsonValue* FindState(JsonValue& data, std::size_t index)
{
    return FindLogicGraphElement(data, { .List = kStates, .Index = index });
}

// The part of the graph where what is in `list` can be named.
JsonValue* WhereNamed(JsonValue& data, std::string_view list, std::size_t state)
{
    return IsLogicStateList(list) ? FindState(data, state) : &data;
}

void AppendKeys(const JsonValue* list, std::vector<std::string>& into)
{
    if (list != nullptr && list->IsArray())
        for (const JsonValue& each : list->AsArray())
            into.push_back(ReadMemberString(each, kKey));
}

// The keys of a list, with those of the list it shares them with: a state's holds and steps are named alike.
std::vector<std::string> KeysBeside(const JsonValue& owner, std::string_view list)
{
    std::vector<std::string> keys;
    AppendKeys(FindMember(owner, list), keys);
    if (list == kLogicFlowSteps)
        AppendKeys(FindMember(owner, kLogicStateHolds), keys);
    if (list == kLogicStateHolds)
        AppendKeys(FindMember(owner, kLogicFlowSteps), keys);
    return keys;
}

std::vector<std::string> AnswersIn(const JsonValue& state)
{
    std::vector<std::string> answers;
    if (const JsonValue* steps = FindMember(state, kLogicFlowSteps); steps != nullptr && steps->IsArray())
        for (const JsonValue& step : steps->AsArray())
            answers.push_back(ReadMemberString(step, kAnswer));
    return answers;
}

std::string KeyBeside(std::string_view wanted, const std::vector<std::string>& taken)
{
    return FirstFreeKey(wanted, [&](const std::string& key) { return std::ranges::find(taken, key) != taken.end(); });
}

// What a new step is called: the last word of its verb, or the member that says what it is.
std::string KeyFor(const JsonValue& step)
{
    const LogicStepKind* kind = LogicStepKindOf(step);
    if (kind == nullptr)
        return "step";
    const std::string verb = ReadMemberString(step, kind->What.Name);
    const bool named = kind->What.Form == LogicMemberForm::Verb || kind->What.Form == LogicMemberForm::Lease;
    return named && !verb.empty() ? verb.substr(verb.rfind('.') + 1) : std::string(kind->What.Name);
}

// Its key first, as it is written by hand.
JsonValue Keyed(std::string key, const JsonValue& members)
{
    JsonValue::Object keyed{ { std::string(kKey), JsonValue(std::move(key)) } };
    for (const auto& [name, member] : members.AsObject())
        if (name != kKey)
            keyed.emplace_back(name, member);
    return JsonValue(std::move(keyed));
}

bool HoldsSteps(std::string_view list)
{
    return list == kLogicFlowSteps || list == kLogicStateHolds;
}
} // namespace

bool IsLogicStateList(std::string_view list)
{
    return HoldsSteps(list) || list == kLogicStateExits;
}

const JsonValue* FindLogicGraphElement(const JsonValue& data, const LogicGraphElement& element)
{
    const JsonValue* owner =
        IsLogicStateList(element.List) ? FindLogicGraphElement(data, { .List = kStates, .Index = element.State }) : &data;
    const JsonValue* list = owner != nullptr ? FindMember(*owner, element.List) : nullptr;
    return list != nullptr && list->IsArray() && element.Index < list->AsArray().size() ? &list->AsArray()[element.Index]
                                                                                        : nullptr;
}

JsonValue* FindLogicGraphElement(JsonValue& data, const LogicGraphElement& element)
{
    return const_cast<JsonValue*>(FindLogicGraphElement(std::as_const(data), element));
}

bool RenameLogicGraphElement(JsonValue& data, const LogicGraphElement& element, std::string_view key)
{
    const GraphList* list = ListNamed(element.List);
    JsonValue* where = WhereNamed(data, element.List, element.State);
    JsonValue* renamed = FindLogicGraphElement(data, element);
    if (list == nullptr || where == nullptr || renamed == nullptr || key.empty())
        return false;
    const std::string before = ReadMemberString(*renamed, kKey);
    if (before == key)
        return true;
    const std::vector<std::string> taken = KeysBeside(*where, element.List);
    if (std::ranges::find(taken, key) != taken.end())
        return false;
    SetMember(*renamed, kKey, JsonValue(std::string(key)));
    if (!before.empty())
        ReplaceLogicReferences(*where, list->NamedAs, before, key);
    return true;
}

bool IsLogicAnswerTaken(const JsonValue& data, const LogicGraphElement& element, std::string_view name)
{
    const JsonValue* state = FindLogicGraphElement(data, { .List = kStates, .Index = element.State });
    const JsonValue* step = FindLogicGraphElement(data, element);
    if (!HoldsSteps(element.List) || name.empty() || step == nullptr || ReadMemberString(*step, kAnswer) == name)
        return false;
    const std::vector<std::string> answers = AnswersIn(*state);
    return std::ranges::find(answers, name) != answers.end();
}

void FollowLogicAnswer(JsonValue& data, const LogicGraphElement& element, std::string_view before)
{
    JsonValue* answering = FindLogicGraphElement(data, element);
    const std::string now = answering != nullptr ? ReadMemberString(*answering, kAnswer) : std::string();
    if (before.empty() || now.empty())
        return;
    // Only the exit itself reads what it heard.
    if (element.List == kLogicStateExits)
    {
        ReplaceLogicReferences(*answering, LogicReferenceKind::Answer, before, now);
        return;
    }
    JsonValue& state = *FindState(data, element.State);
    for (const std::string_view list : { kLogicFlowSteps, kLogicStateHolds, kLogicStateExits })
        if (JsonValue* elements = FindMember(state, list); elements != nullptr && elements->IsArray())
            for (JsonValue& each : elements->AsArray())
                // An exit that heard something by that name reads its own.
                if (list != kLogicStateExits || ReadMemberString(each, kAnswer) != before)
                    ReplaceLogicReferences(each, LogicReferenceKind::Answer, before, now);
}

bool AddLogicGraphElement(JsonValue& data, std::string_view list, std::size_t state, std::string_view choice,
                          const LogicGraphOutline& outline)
{
    const GraphList* added = ListNamed(list);
    JsonValue* owner = WhereNamed(data, list, state);
    if (added == nullptr || owner == nullptr)
        return false;
    std::optional<JsonValue> members =
        HoldsSteps(list) ? NewLogicStep(choice, outline.StepAt(state, list, {})) : JsonParse(added->Members);
    if (!members)
        return false;
    const std::string wanted = HoldsSteps(list) ? KeyFor(*members) : std::string(added->FirstKey);
    JsonValue element = Keyed(KeyBeside(wanted, KeysBeside(*owner, list)), *members);
    if (FindMember(*owner, list) == nullptr)
        SetMember(*owner, list, JsonValue(JsonValue::Array{}));
    JsonValue& elements = *FindMember(*owner, list);
    InsertDataArrayElement(elements, elements.Size(), std::move(element));
    return true;
}

bool AddLogicStepAt(JsonValue& data, const LogicGraphElement& step, std::string_view outlet, std::string_view choice,
                    const LogicGraphOutline& outline)
{
    JsonValue* before = step.List == kLogicFlowSteps ? FindLogicGraphElement(data, step) : nullptr;
    if (before == nullptr)
        return false;
    const std::vector<LogicOutlet> outlets = LogicOutletsOf(*before);
    const auto from = std::ranges::find(outlets, outlet, &LogicOutlet::Key);
    std::optional<JsonValue> added =
        from != outlets.end() ? NewLogicStep(choice, outline.StepAt(step.State, step.List, {})) : std::nullopt;
    const LogicStepKind* kind = added ? LogicStepKindOf(*added) : nullptr;
    if (kind == nullptr || kind->Part == LogicStepPart::Start)
        return false;
    JsonValue& state = *FindState(data, step.State);
    const std::string key = KeyBeside(KeyFor(*added), KeysBeside(state, step.List));
    if (!from->To.empty() && kind->Part != LogicStepPart::Finish)
        SetMember(*added, kLogicNextMember.Name, JsonValue(from->To));
    if (!LeadLogicOutlet(*before, outlet, key))
        return false;
    JsonValue& steps = *FindMember(state, step.List);
    InsertDataArrayElement(steps, steps.Size(), Keyed(key, *added));
    return true;
}

void LeadLogicStateExit(JsonValue& exit, std::string_view state)
{
    EraseMember(exit, state.empty() ? kLeadsTo : kEnds);
    SetMember(exit, state.empty() ? kEnds : kLeadsTo,
              state.empty() ? JsonValue(true) : JsonValue(std::string(state)));
}

std::optional<LogicGraphElement> DuplicateLogicGraphElement(JsonValue& data, const LogicGraphElement& element)
{
    JsonValue* owner = WhereNamed(data, element.List, element.State);
    const JsonValue* original = FindLogicGraphElement(std::as_const(data), element);
    if (owner == nullptr || original == nullptr || !original->IsObject())
        return std::nullopt;
    JsonValue copy = Keyed(KeyBeside(ReadMemberString(*original, kKey), KeysBeside(*owner, element.List)), *original);
    // Two steps of a state cannot answer to one name.
    if (const std::string answer = ReadMemberString(copy, kAnswer); HoldsSteps(element.List) && !answer.empty())
    {
        const std::string own = KeyBeside(answer, AnswersIn(*owner));
        SetMember(copy, kAnswer, JsonValue(own));
        ReplaceLogicReferences(copy, LogicReferenceKind::Answer, answer, own);
    }
    // Nor be drawn in one place.
    EraseMember(copy, kLogicDrawnAt);
    JsonValue& elements = *FindMember(*owner, element.List);
    LogicGraphElement added = element;
    added.Index = element.List == kLogicStateExits ? element.Index + 1 : elements.Size();
    InsertDataArrayElement(elements, added.Index, std::move(copy));
    return added;
}

bool DeleteLogicGraphElement(JsonValue& data, const LogicGraphElement& element)
{
    JsonValue* owner = WhereNamed(data, element.List, element.State);
    const JsonValue* deleted = FindLogicGraphElement(std::as_const(data), element);
    if (owner == nullptr || deleted == nullptr)
        return false;
    const std::string key = ReadMemberString(*deleted, kKey);
    const std::string next = ReadMemberString(*deleted, kLogicNextMember.Name);
    if (DeleteDataArrayElement(*FindMember(*owner, element.List), element.Index) != DataArrayEditResult::Applied)
        return false;
    if (element.List == kLogicFlowSteps && !key.empty())
        LeadPastLogicStep(*owner, key, next != key ? next : std::string());
    return true;
}
