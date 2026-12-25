#include "logic/LogicMemberForms.h"

#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <vector>

// Members that name something else of the same graph: a step, a state, a variable, a list.

namespace
{
constexpr std::string_view kNone = "None";

std::vector<std::string> StepNames(const LogicMembers& members)
{
    std::vector<std::string> names;
    for (const LogicStepDesc& step : members.Place.FlowSteps())
        if (step.Key != members.Place.Key)
            names.push_back(step.Key);
    return names;
}

std::vector<std::string> HoldNames(const LogicMembers& members)
{
    std::vector<std::string> names;
    for (const LogicStepDesc& step : members.Place.Steps)
        if (step.Kind != nullptr && step.Kind->Part == LogicStepPart::Hold)
            names.push_back(step.Key);
    return names;
}

std::vector<std::string> StateNames(const LogicMembers& members)
{
    return { members.Place.States.begin(), members.Place.States.end() };
}

std::vector<ReadableValue> WholesOf(const LogicMembers& members, std::string_view source)
{
    const ReadableSource* found = members.Place.Names.Source(source);
    std::vector<ReadableValue> wholes = found != nullptr ? found->Values : std::vector<ReadableValue>{};
    std::erase_if(wholes, [](const ReadableValue& each) { return FindMember(each.Written, "member") != nullptr; });
    return wholes;
}

std::vector<std::string> VariableNames(const LogicMembers& members)
{
    std::vector<std::string> names;
    for (const ReadableValue& variable : WholesOf(members, "variable"))
        names.push_back(variable.Name);
    return names;
}

std::vector<std::string> ListNames(const LogicMembers& members)
{
    std::vector<std::string> names;
    for (const ReadableValue& slot : WholesOf(members, "slot"))
        if (slot.Field.Kind == DataFieldKind::Array)
            names.push_back(slot.Name);
    return names;
}

using NamesOffered = std::vector<std::string> (*)(const LogicMembers&);

template <NamesOffered Offered>
void NameRows(const LogicMemberView& view, PropertyNode& into)
{
    const std::vector<std::string> names = Offered(view.Members);
    std::vector<std::string_view> choices(names.begin(), names.end());
    if (!view.Stays())
        choices.insert(choices.begin(), kNone);
    const std::string written = view.Text();
    into.Children.push_back(OpenChoiceProperty(view.Key, view.Label(), std::move(choices),
                                               view.Written() != nullptr || view.Stays() ? written : kNone,
                                               view.Summary()));
}

template <NamesOffered Offered>
bool SetName(const LogicMemberEdit& edit, std::string_view value)
{
    if (value == kNone && !edit.View().Stays())
        return edit.Write(JsonValue());
    const std::vector<std::string> names = Offered(edit.Members);
    return std::ranges::find(names, value) != names.end() && edit.Write(TextValue(value));
}

// A value written for a variable of one kind is none for another's.
bool SetVariable(const LogicMemberEdit& edit, std::string_view value)
{
    const ReadableValue* before = LogicVariableNamed(edit.Owner, edit.Members);
    if (!SetName<VariableNames>(edit, value))
        return false;
    const ReadableValue* after = LogicVariableNamed(edit.Owner, edit.Members);
    if (before != nullptr && after != nullptr && before->Field.Kind == after->Field.Kind)
        return true;
    for (const LogicStepMember& member : edit.Members.Others)
        if (member.Form == LogicMemberForm::Value)
            EraseMember(edit.Owner, member.Name);
    StartLogicMembers(edit.Owner, edit.Members);
    return true;
}

template <NamesOffered Offered>
JsonValue FirstName(const LogicMemberView& view)
{
    const std::vector<std::string> names = Offered(view.Members);
    return names.empty() ? TextValue({}) : TextValue(names.front());
}

template <NamesOffered Offered>
constexpr LogicMemberRowForm Naming(LogicMemberForm form)
{
    return { .Form = form, .Rows = NameRows<Offered>, .Set = SetName<Offered>, .Act = nullptr, .Starts = FirstName<Offered> };
}
} // namespace

const ReadableValue* LogicVariableNamed(const JsonValue& owner, const LogicMembers& members)
{
    const ReadableSource* variables = members.Place.Names.Source("variable");
    if (variables == nullptr || members.What == nullptr || members.What->Form != LogicMemberForm::Variable)
        return nullptr;
    const auto found = std::ranges::find(variables->Values, ReadMemberString(owner, members.What->Name),
                                         &ReadableValue::Name);
    return found != variables->Values.end() ? &*found : nullptr;
}

const LogicMemberRowForm kStepRows = Naming<StepNames>(LogicMemberForm::Step);
const LogicMemberRowForm kHoldStepRows = Naming<HoldNames>(LogicMemberForm::HoldStep);
const LogicMemberRowForm kStateRows = Naming<StateNames>(LogicMemberForm::State);
const LogicMemberRowForm kVariableRows{ .Form = LogicMemberForm::Variable, .Rows = NameRows<VariableNames>,
                                        .Set = SetVariable, .Starts = FirstName<VariableNames> };
const LogicMemberRowForm kListSlotRows = Naming<ListNames>(LogicMemberForm::ListSlot);
