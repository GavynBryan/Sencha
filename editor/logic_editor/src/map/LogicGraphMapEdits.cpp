#include "map/LogicGraphMapEdits.h"

#include "json/JsonObjectEdit.h"
#include "logic/LogicGraphOutline.h"
#include "logic/LogicOutlets.h"
#include "map/LogicGraphMap.h"
#include "map/LogicMapKeys.h"

#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <tuple>
#include <vector>

namespace
{
constexpr std::string_view kStates = "states";
constexpr std::string_view kKey = "key";
constexpr Vec2d kBesideStep(350.0f, 0.0f);

void DrawAt(JsonValue& element, Vec2d at)
{
    SetMember(element, kLogicDrawnAt, JsonValue(JsonValue::Array{ JsonValue(static_cast<double>(at.X)),
                                                                  JsonValue(static_cast<double>(at.Y)) }));
}

std::string KeyOf(const JsonValue& data, const LogicGraphElement& element)
{
    const JsonValue* found = FindLogicGraphElement(data, element);
    return found != nullptr ? ReadMemberString(*found, kKey) : std::string();
}

// The last of a list, which is where one is added.
LogicGraphElement LastOf(const JsonValue& data, std::string_view list, std::size_t state)
{
    LogicGraphElement last{ .List = list, .Index = 0, .State = state };
    while (FindLogicGraphElement(data, { .List = list, .Index = last.Index + 1, .State = state }) != nullptr)
        ++last.Index;
    return last;
}

// The state a box stands for, by its key, and empty for the end of the graph.
std::optional<std::string> StateOfBox(const JsonValue& data, std::string_view box)
{
    if (box == kLogicMapEnd)
        return std::string();
    const std::optional<LogicMapPart> part = ParseLogicMapKey(data, box);
    std::string state = part && part->Element.List == kStates ? KeyOf(data, part->Element) : std::string();
    return state.empty() ? std::nullopt : std::optional(std::move(state));
}

// The step a wire may lead to: any of the same state that no flow begins at.
std::string StepOfBox(const JsonValue& data, std::string_view box, std::size_t state)
{
    const std::optional<LogicMapPart> part = ParseLogicMapKey(data, box);
    if (!part || part->Element.List != kLogicFlowSteps || part->Element.State != state)
        return {};
    const JsonValue& step = *FindLogicGraphElement(data, part->Element);
    const LogicStepKind* kind = LogicStepKindOf(step);
    return kind != nullptr && kind->Part == LogicStepPart::Start ? std::string() : ReadMemberString(step, kKey);
}

std::optional<std::string> AddExit(JsonValue& data, std::size_t from, std::string_view to,
                                   const LogicGraphOutline& outline)
{
    if (!AddLogicGraphElement(data, kLogicStateExits, from, {}, outline))
        return std::nullopt;
    const LogicGraphElement added = LastOf(data, kLogicStateExits, from);
    LeadLogicStateExit(*FindLogicGraphElement(data, added), to);
    return LogicMapKey(data, added);
}

// What an arrow between states stands for, led to another.
bool LeadStateArrow(JsonValue& data, const LogicGraphElement& element, const std::string& to)
{
    JsonValue& written = *FindLogicGraphElement(data, element);
    if (element.List == kLogicStateExits)
    {
        LeadLogicStateExit(written, to);
        return true;
    }
    const LogicStepKind* kind = LogicStepKindOf(written);
    if (kind == nullptr || kind->What.Form != LogicMemberForm::State || to.empty())
        return false;
    SetMember(written, kind->What.Name, JsonValue(to));
    return true;
}
} // namespace

bool MoveOnLogicMap(JsonValue& data, std::span<const MapMove::Place> places)
{
    bool moved = false;
    for (const MapMove::Place& place : places)
        if (const std::optional<LogicMapPart> part = ParseLogicMapKey(data, place.Box); part && part->Outlet.empty())
        {
            DrawAt(*FindLogicGraphElement(data, part->Element), place.At);
            moved = true;
        }
    return moved;
}

bool ForgetPlacesOnLogicMap(JsonValue& data, std::span<const std::string> boxes)
{
    bool forgotten = false;
    for (const std::string& box : boxes)
        if (const std::optional<LogicMapPart> part = ParseLogicMapKey(data, box); part && part->Outlet.empty())
        {
            JsonValue& element = *FindLogicGraphElement(data, part->Element);
            forgotten |= FindMember(element, kLogicDrawnAt) != nullptr;
            EraseMember(element, kLogicDrawnAt);
        }
    return forgotten;
}

std::optional<std::string> ConnectOnLogicMap(JsonValue& data, const MapConnect& arrow, const LogicGraphOutline& outline)
{
    const std::optional<LogicMapPart> from = ParseLogicMapKey(data, arrow.From);
    if (!from || !arrow.To)
        return std::nullopt;
    if (from->Element.List == kStates)
    {
        const std::optional<std::string> to = StateOfBox(data, *arrow.To);
        return to ? AddExit(data, from->Element.Index, *to, outline) : std::nullopt;
    }
    const std::string to = StepOfBox(data, *arrow.To, from->Element.State);
    if (!arrow.Outlet || to.empty()
        || !LeadLogicOutlet(*FindLogicGraphElement(data, from->Element), *arrow.Outlet, to))
        return std::nullopt;
    return LogicMapKey(data, from->Element, *arrow.Outlet);
}

bool LeadOnLogicMap(JsonValue& data, const MapReconnect& arrow)
{
    const std::optional<LogicMapPart> part = ParseLogicMapKey(data, arrow.Arrow);
    if (!part)
        return false;
    if (part->Outlet.empty())
    {
        const std::optional<std::string> to = arrow.To ? StateOfBox(data, *arrow.To) : std::nullopt;
        return to && LeadStateArrow(data, part->Element, *to);
    }
    const std::string to = arrow.To ? StepOfBox(data, *arrow.To, part->Element.State) : std::string();
    return (!arrow.To || !to.empty()) && LeadLogicOutlet(*FindLogicGraphElement(data, part->Element), part->Outlet, to);
}

std::optional<std::string> AddStateOnLogicMap(JsonValue& data, std::optional<Vec2d> at, const std::optional<std::string>& from,
                                              const LogicGraphOutline& outline)
{
    const std::optional<LogicMapPart> before = from ? ParseLogicMapKey(data, *from) : std::nullopt;
    if ((from && !before) || !AddLogicGraphElement(data, kStates, 0, {}, outline))
        return std::nullopt;
    const LogicGraphElement added = LastOf(data, kStates, 0);
    if (at)
        DrawAt(*FindLogicGraphElement(data, added), *at);
    if (before && !AddExit(data, before->Element.Index, KeyOf(data, added), outline))
        return std::nullopt;
    return LogicMapKey(data, added);
}

std::optional<std::string> AddStepOnLogicMap(JsonValue& data, const LogicStepWanted& wanted, std::string_view choice,
                                             const LogicGraphOutline& outline)
{
    const bool did = wanted.After ? AddLogicStepAt(data, *wanted.After, wanted.Outlet, choice, outline)
                                  : AddLogicGraphElement(data, kLogicFlowSteps, wanted.State, choice, outline);
    if (!did)
        return std::nullopt;
    const LogicGraphElement added = LastOf(data, kLogicFlowSteps, wanted.State);
    // Beside a step put by hand, which the map's own columns say nothing of.
    std::optional<Vec2d> at = wanted.At;
    if (!at && wanted.After)
        if (const std::optional<Vec2d> before = LogicDrawnAt(*FindLogicGraphElement(data, *wanted.After)))
            at = *before + kBesideStep;
    if (at)
        DrawAt(*FindLogicGraphElement(data, added), *at);
    return LogicMapKey(data, added);
}

std::optional<std::string> AddHoldOnLogicMap(JsonValue& data, std::size_t state, std::string_view choice,
                                             const LogicGraphOutline& outline)
{
    if (!AddLogicGraphElement(data, kLogicStateHolds, state, choice, outline))
        return std::nullopt;
    return LogicMapKey(data, LastOf(data, kLogicStateHolds, state));
}

bool DeleteOnLogicMap(JsonValue& data, std::span<const std::string> keys)
{
    std::vector<LogicMapPart> parts;
    for (const std::string& key : keys)
        if (std::optional<LogicMapPart> part = ParseLogicMapKey(data, key))
            parts.push_back(std::move(*part));
    // Wires while every element is still where its key says, the last of a list's first.
    std::ranges::sort(parts, std::ranges::greater(), [](const LogicMapPart& part) {
        return std::tuple(!part.Outlet.empty(), part.Element.List != kStates, part.Element.State, part.Element.Index,
                          part.Outlet.size(), part.Outlet);
    });
    bool deleted = false;
    for (const LogicMapPart& part : parts)
    {
        JsonValue* element = FindLogicGraphElement(data, part.Element);
        deleted |= element != nullptr
            && (part.Outlet.empty() ? DeleteLogicGraphElement(data, part.Element)
                                    : LeadLogicOutlet(*element, part.Outlet, {}));
    }
    return deleted;
}
