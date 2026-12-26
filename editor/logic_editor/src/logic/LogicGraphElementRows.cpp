#include "logic/LogicGraphElementRows.h"

#include "json/JsonObjectEdit.h"
#include "logic/LogicMemberRows.h"
#include "logic/LogicStepRows.h"
#include "logic/LogicStepWords.h"
#include "logic/LogicVariableRows.h"
#include "properties/SettingProperties.h"

#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/HeardEvent.h>

#include <algorithm>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kKey = "key";
constexpr std::string_view kAnswer = "as";
constexpr std::string_view kLeadsTo = "to";
constexpr std::string_view kEnds = "end";
constexpr std::string_view kGraphEnds = "The graph ends";

struct ElementAt
{
    const JsonValue& Data;
    const LogicGraphElement& Element;
    const LogicGraphSheet& Sheet;

    [[nodiscard]] AuthoredWording Wording() const { return { .Names = Sheet.Outline.Names(), .Definition = &Data }; }

    [[nodiscard]] LogicStepPlace StepAs(const JsonValue& step) const
    {
        return Sheet.Outline.StepAt(Element.State, Element.List, ReadMemberString(step, kKey));
    }
};

struct ElementRows
{
    std::string_view List;
    std::string (*Title)(const ElementAt& at, const JsonValue& element) = nullptr;
    void (*Rows)(const ElementAt& at, const JsonValue& element, PropertyNode& card) = nullptr;
    // Whether it lays out `member` itself, rather than the schema.
    bool (*Owns)(std::string_view member) = nullptr;
    bool (*Set)(const ElementAt& at, JsonValue& element, std::string_view part, std::string_view value) = nullptr;
    bool (*Act)(const ElementAt& at, JsonValue& element, std::string_view part, std::string_view verb,
                std::string_view choice) = nullptr;
};

bool AllButItsKey(std::string_view member)
{
    return member != kKey;
}

// Steps, and what a state holds.

std::string StepTitle(const ElementAt& at, const JsonValue& step)
{
    return std::format("{} ({})", LogicStepSentence(step, at.Wording()), ReadMemberString(step, kKey));
}

void StepRows(const ElementAt& at, const JsonValue& step, PropertyNode& card)
{
    const std::string key = card.Key;
    AppendLogicStepRows(key, step, at.StepAs(step), card);
}

bool SetStep(const ElementAt& at, JsonValue& step, std::string_view part, std::string_view value)
{
    return SetLogicStepValue(step, at.StepAs(step), part, value);
}

bool ActOnStep(const ElementAt& at, JsonValue& step, std::string_view part, std::string_view verb,
               std::string_view choice)
{
    return ActOnLogicStep(step, at.StepAs(step), part, verb, choice);
}

// Exits.

// What is said of an event has nothing to be about without one; where it is written so, it can still be cleared.
bool HasUseFor(const JsonValue& exit, std::string_view member)
{
    return std::ranges::find(kHeardOfEvent, member) == kHeardOfEvent.end() || FindMember(exit, member) != nullptr
        || FindMember(exit, "on_event") != nullptr;
}

// Calls `use` with what an exit is written with but where it leads, which is one row of its own here.
template <typename Use>
auto WithExitMembers(const ElementAt& at, const JsonValue& exit, Use&& use)
{
    std::vector<LogicStepMember> members;
    std::ranges::copy_if(LogicStateExitMembers(), std::back_inserter(members), [&](const LogicStepMember& member) {
        return member.Name != kLeadsTo && member.Name != kEnds && HasUseFor(exit, member.Name);
    });
    const LogicStepPlace place = at.Sheet.Outline.StepAt(at.Element.State, at.Element.List, {});
    AuthoringNames names = place.Names;
    if (const AuthoredEventDefinition* event = names.Event(ReadMemberString(exit, "on_event")))
        if (const std::string answer = ReadMemberString(exit, kAnswer); !answer.empty())
            names = NamesWithAnswer(names, answer, event->Payload);
    return use(LogicMembers{ .Others = members, .Place = place, .Names = names });
}

std::string ExitTitle(const ElementAt& at, const JsonValue& exit)
{
    const std::string to = ReadMemberString(exit, kLeadsTo);
    return std::format("{} \xE2\x86\x92 {} ({})", LogicStateExitSentence(exit, at.Wording()),
                       to.empty() ? std::string(kGraphEnds) : WordsForNamed(at.Wording(), "states", to),
                       ReadMemberString(exit, kKey));
}

void ExitRows(const ElementAt& at, const JsonValue& exit, PropertyNode& card)
{
    std::vector<std::string_view> states{ kGraphEnds };
    states.insert(states.end(), at.Sheet.Outline.States().begin(), at.Sheet.Outline.States().end());
    const std::string to = ReadMemberString(exit, kLeadsTo);
    card.Children.push_back(OpenChoiceProperty(std::format("{}.{}", card.Key, kLeadsTo), "Leads to", std::move(states),
                                               to.empty() ? kGraphEnds : std::string_view(to)));
    WithExitMembers(at, exit, [&](const LogicMembers& members) {
        const std::string key = card.Key;
        AppendLogicMemberRows(key, exit, members, card);
    });
}

bool LeadExitTo(const ElementAt& at, JsonValue& exit, std::string_view state)
{
    const bool ends = state == kGraphEnds;
    if (!ends && std::ranges::find(at.Sheet.Outline.States(), state) == at.Sheet.Outline.States().end())
        return false;
    LeadLogicStateExit(exit, ends ? std::string_view() : state);
    return true;
}

bool SetExit(const ElementAt& at, JsonValue& exit, std::string_view part, std::string_view value)
{
    if (part == kLeadsTo)
        return LeadExitTo(at, exit, value);
    return WithExitMembers(at, exit, [&](const LogicMembers& members) {
        return SetLogicMember(exit, members, part, value);
    });
}

bool ActOnExit(const ElementAt& at, JsonValue& exit, std::string_view part, std::string_view verb,
               std::string_view choice)
{
    return WithExitMembers(at, exit, [&](const LogicMembers& members) {
        return ActOnLogicMember(exit, members, part, verb, choice);
    });
}

// Variables.

std::string VariableTitle(const ElementAt&, const JsonValue& variable)
{
    return ReadMemberString(variable, kKey);
}

LogicVariableChoices VariableChoices(const ElementAt& at)
{
    return { .AtStart = at.Sheet.Outline.NamesAtStart(), .DataTypes = at.Sheet.DataTypes };
}

void VariableRows(const ElementAt& at, const JsonValue& variable, PropertyNode& card)
{
    AppendLogicVariableRows(variable, VariableChoices(at), card);
}

bool SetVariable(const ElementAt& at, JsonValue& variable, std::string_view part, std::string_view value)
{
    return SetLogicVariable(variable, VariableChoices(at), part, value);
}

constexpr ElementRows kElementRows[] = {
    { kLogicFlowSteps, StepTitle, StepRows, AllButItsKey, SetStep, ActOnStep },
    { kLogicStateHolds, StepTitle, StepRows, AllButItsKey, SetStep, ActOnStep },
    { kLogicStateExits, ExitTitle, ExitRows, AllButItsKey, SetExit, ActOnExit },
    { "variables", VariableTitle, VariableRows, AllButItsKey, SetVariable, nullptr },
};

const ElementRows* RowsOf(std::string_view list)
{
    const auto found = std::ranges::find(kElementRows, list, &ElementRows::List);
    return found != std::end(kElementRows) ? &*found : nullptr;
}
} // namespace

std::string LogicGraphElementTitle(const JsonValue& data, const LogicGraphElement& element,
                                   const LogicGraphOutline& outline)
{
    const JsonValue* titled = FindLogicGraphElement(data, element);
    if (titled == nullptr)
        return {};
    const ElementRows* rows = RowsOf(element.List);
    const LogicGraphSheet sheet{ .Outline = outline, .DataTypes = {} };
    const ElementAt at{ data, element, sheet };
    return rows != nullptr ? rows->Title(at, *titled)
                           : WordsForNamed(at.Wording(), element.List, ReadMemberString(*titled, kKey));
}

void AppendLogicGraphElementRows(const JsonValue& data, const LogicGraphElement& element,
                                 const LogicGraphSheet& sheet, PropertyNode& card)
{
    const ElementRows* rows = RowsOf(element.List);
    const JsonValue* shown = FindLogicGraphElement(data, element);
    if (rows == nullptr || shown == nullptr)
        return;
    const ElementAt at{ data, element, sheet };
    card.Descriptor.Label = rows->Title(at, *shown);
    rows->Rows(at, *shown, card);
}

bool IsLogicGraphElementRow(const LogicGraphKey& key)
{
    const ElementRows* rows = RowsOf(key.Element.List);
    return key.Rest == kKey || (!key.Rest.empty() && rows != nullptr && rows->Owns(key.Rest));
}

bool SetLogicGraphElementRow(JsonValue& data, const LogicGraphKey& key, const LogicGraphSheet& sheet,
                             std::string_view value)
{
    if (key.Rest == kKey)
        return RenameLogicGraphElement(data, key.Element, value);
    const ElementRows* rows = RowsOf(key.Element.List);
    JsonValue* element = FindLogicGraphElement(data, key.Element);
    if (rows == nullptr || element == nullptr)
        return false;
    const std::string answered = ReadMemberString(*element, kAnswer);
    if (key.Rest == kAnswer && IsLogicAnswerTaken(data, key.Element, value))
        return false;
    if (!rows->Set({ data, key.Element, sheet }, *element, key.Rest, value))
        return false;
    if (key.Rest == kAnswer)
        FollowLogicAnswer(data, key.Element, answered);
    return true;
}

bool ActOnLogicGraphElementRow(JsonValue& data, const LogicGraphKey& key, const LogicGraphSheet& sheet,
                               std::string_view verb, std::string_view choice)
{
    const ElementRows* rows = RowsOf(key.Element.List);
    JsonValue* element = FindLogicGraphElement(data, key.Element);
    return rows != nullptr && rows->Act != nullptr && element != nullptr
        && rows->Act({ data, key.Element, sheet }, *element, key.Rest, verb, choice);
}
