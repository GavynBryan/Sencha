#include "map/DecisionParts.h"

#include "data/DataPath.h"
#include "data/FollowListElement.h"
#include "json/JsonObjectEdit.h"

#include <core/json/JsonStringify.h>

#include <algorithm>
#include <format>
#include <span>
#include <vector>

namespace
{
constexpr std::string_view kStates = "states";
constexpr std::string_view kExits = "exits";
constexpr std::string_view kFromAnyState = "from_any_state";
constexpr std::string_view kName = "name";

const JsonValue* ElementAt(const JsonValue* list, std::size_t index)
{
    const JsonValue::Array& elements = JsonElementsOf(list);
    return index < elements.size() ? &elements[index] : nullptr;
}

std::optional<std::size_t> StateNamed(const JsonValue& data, std::string_view name)
{
    const JsonValue::Array& states = JsonElementsOf(FindMember(data, kStates));
    const auto found = std::ranges::find_if(
        states, [&](const JsonValue& state) { return !name.empty() && ReadMemberString(state, kName) == name; });
    return found != states.end() ? std::optional(static_cast<std::size_t>(found - states.begin())) : std::nullopt;
}

// The exits of `state`, or those every state has.
const JsonValue* ExitsOf(const JsonValue& data, std::optional<std::size_t> state)
{
    const JsonValue* owner = state ? ElementAt(FindMember(data, kStates), *state) : &data;
    return owner != nullptr ? FindMember(*owner, state ? kExits : kFromAnyState) : nullptr;
}

bool IsMember(const DataPathStep& step, std::string_view name)
{
    return step.Kind == DataPathStepKind::Member && step.Key == name;
}

std::optional<std::size_t> StateAt(const JsonValue& data, const DataPathStep& step)
{
    if (step.Kind == DataPathStepKind::Index)
        return step.Index;
    return step.Kind == DataPathStepKind::Keyed ? StateNamed(data, step.Key) : std::nullopt;
}

// Whether `steps` are "<list>[<index>]".
bool IsElementOf(std::span<const DataPathStep> steps, std::string_view list)
{
    return steps.size() == 2 && IsMember(steps.front(), list) && steps.back().Kind == DataPathStepKind::Index;
}

// The part whose path these steps are, whether or not it is there.
std::optional<DecisionPart> PartOfSteps(const JsonValue& data, std::span<const DataPathStep> steps)
{
    if (steps.size() == 1 && IsMember(steps.front(), kFromAnyState))
        return DecisionPart{};
    if (IsElementOf(steps, kFromAnyState))
        return DecisionPart{ .State = std::nullopt, .Exit = steps.back().Index };
    if (steps.size() < 2 || !IsMember(steps.front(), kStates))
        return std::nullopt;
    const std::optional<std::size_t> state = StateAt(data, steps[1]);
    const std::span<const DataPathStep> inState = steps.subspan(2);
    if (!state || !(inState.empty() || IsElementOf(inState, kExits)))
        return std::nullopt;
    return DecisionPart{ .State = state, .Exit = inState.empty() ? std::nullopt : std::optional(inState.back().Index) };
}

std::vector<std::string> NamesOfStates(const JsonValue& data)
{
    std::vector<std::string> names;
    for (const JsonValue& state : JsonElementsOf(FindMember(data, kStates)))
        names.push_back(ReadMemberString(state, kName));
    return names;
}

// An exit has no name, so all it says stands for one.
std::vector<std::string> ExitsInFull(const JsonValue* exits)
{
    std::vector<std::string> said;
    for (const JsonValue& exit : JsonElementsOf(exits))
        said.push_back(JsonStringify(exit));
    return said;
}

std::string PathIn(std::string state, const DecisionPart& part)
{
    if (!part.Exit)
        return state;
    return std::format("{}{}[{}]", state, part.State ? ".exits" : "", *part.Exit);
}
} // namespace

const JsonValue* FindDecisionPart(const JsonValue& data, const DecisionPart& part)
{
    if (part.Exit)
        return ElementAt(ExitsOf(data, part.State), *part.Exit);
    return part.State ? ElementAt(FindMember(data, kStates), *part.State) : FindMember(data, kFromAnyState);
}

std::string DecisionPartPath(const DecisionPart& part)
{
    return PathIn(part.State ? std::format("{}.{}[{}]", kDataPathRoot, kStates, *part.State)
                             : std::format("{}.{}", kDataPathRoot, kFromAnyState),
                  part);
}

std::string DecisionPartPathByName(const JsonValue& data, const DecisionPart& part)
{
    const std::vector<std::string> names = NamesOfStates(data);
    if (!part.State || *part.State >= names.size() || !NamesOnlyOne(names, names[*part.State]))
        return DecisionPartPath(part);
    return PathIn(std::format("{}.{}{{{}}}", kDataPathRoot, kStates, names[*part.State]), part);
}

std::optional<DecisionPartAt> FindDecisionPartAt(const JsonValue& data, std::string_view path)
{
    for (std::optional<std::string_view> within = path; within; within = DataPathParent(*within))
    {
        const std::optional<std::vector<DataPathStep>> steps = ParseDataPath(*within);
        if (!steps)
            return std::nullopt;
        if (const std::optional<DecisionPart> part = PartOfSteps(data, *steps);
            part && FindDecisionPart(data, *part) != nullptr)
            return DecisionPartAt{ .Part = *part, .Rest = path.substr(within->size()) };
    }
    return std::nullopt;
}

std::optional<DecisionPart> FollowDecisionPart(const JsonValue& before, const JsonValue& now, const DecisionPart& part)
{
    DecisionPart followed = part;
    if (part.State)
    {
        followed.State = FollowListElement(NamesOfStates(before), NamesOfStates(now), *part.State);
        if (!followed.State)
            return std::nullopt;
    }
    if (part.Exit)
    {
        followed.Exit = FollowListElement(ExitsInFull(ExitsOf(before, part.State)),
                                          ExitsInFull(ExitsOf(now, followed.State)), *part.Exit);
        if (!followed.Exit)
            return std::nullopt;
    }
    return FindDecisionPart(now, followed) != nullptr ? std::optional(followed) : std::nullopt;
}

std::optional<std::size_t> DecisionStateStartedIn(const JsonValue& data)
{
    const std::string start = ReadMemberString(data, "start");
    if (!start.empty())
        return StateNamed(data, start);
    return JsonElementsOf(FindMember(data, kStates)).empty() ? std::nullopt : std::optional<std::size_t>(0);
}

std::optional<std::size_t> DecisionStateLedTo(const JsonValue& data, const JsonValue& exit)
{
    return StateNamed(data, ReadMemberString(exit, "to"));
}

std::string DecisionPartTitle(const JsonValue& data, const DecisionPart& part)
{
    const JsonValue* written = FindDecisionPart(data, part);
    if (!part.State && !part.Exit)
        return "From any state";
    const std::string name = written != nullptr ? ReadMemberString(*written, part.Exit ? "to" : kName) : std::string();
    const std::string_view said = name.empty() ? std::string_view("\xE2\x80\xA6") : std::string_view(name);
    return part.Exit ? std::format("To {}", said) : std::string(said);
}
