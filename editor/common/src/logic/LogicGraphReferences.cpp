#include "logic/LogicGraphReferences.h"

#include "data/JsonObjectEdit.h"
#include "logic/LogicExitRows.h"
#include "logic/LogicGraphOutline.h"

#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/LogicStepKind.h>

#include <functional>
#include <span>
#include <string>

namespace
{
bool Names(LogicMemberForm form, LogicReferenceKind kind)
{
    switch (kind)
    {
    case LogicReferenceKind::State: return form == LogicMemberForm::State;
    case LogicReferenceKind::Step: return NamesLogicStep(form);
    case LogicReferenceKind::Slot: return form == LogicMemberForm::ListSlot;
    case LogicReferenceKind::Variable: return form == LogicMemberForm::Variable;
    default: return false;
    }
}

// The member a value that reads one is written with; empty for what no value reads.
std::string_view ValueMemberOf(LogicReferenceKind kind)
{
    switch (kind)
    {
    case LogicReferenceKind::Slot: return "slot";
    case LogicReferenceKind::Variable: return "variable";
    case LogicReferenceKind::Parameter: return "param";
    case LogicReferenceKind::Answer: return "result";
    default: return {};
    }
}

// Changes the name in a member, or answers false for the member to go.
using ChangeName = std::function<bool(LogicMemberForm form, JsonValue& name)>;

void ChangeNamesIn(JsonValue& owner, std::span<const LogicStepMember> members, const ChangeName& change);

// Each of several under one member: the exits by reason, or a list whose elements are names or objects.
void ChangeEachIn(JsonValue& several, const LogicStepMember& member, const ChangeName& change)
{
    if (member.Form == LogicMemberForm::RefusalExits && several.IsObject())
        std::erase_if(several.AsObject(),
                      [&](auto& exit) { return exit.second.IsString() && !change(LogicMemberForm::Exit, exit.second); });
    if (member.Form != LogicMemberForm::List || !several.IsArray())
        return;
    const bool alone = member.Each.size() == 1 && member.Each.front().Name.empty();
    if (alone)
        std::erase_if(several.AsArray(), [&](JsonValue& name) {
            return name.IsString() && !change(member.Each.front().Form, name);
        });
    else
        for (JsonValue& each : several.AsArray())
            ChangeNamesIn(each, member.Each, change);
}

void ChangeNamesIn(JsonValue& owner, std::span<const LogicStepMember> members, const ChangeName& change)
{
    for (const LogicStepMember& member : members)
    {
        JsonValue* written = FindMember(owner, member.Name);
        if (written == nullptr)
            continue;
        ChangeEachIn(*written, member, change);
        if (written->IsString() && !change(member.Form, *written))
            EraseMember(owner, member.Name);
    }
}

void ChangeNamesInList(JsonValue& state, std::string_view list, const ChangeName& change)
{
    JsonValue* elements = FindMember(state, list);
    if (elements == nullptr || !elements->IsArray())
        return;
    for (JsonValue& element : elements->AsArray())
    {
        if (list == kLogicStateExits)
        {
            ChangeNamesIn(element, LogicStateExitMembers(), change);
            continue;
        }
        const LogicStepKind* kind = LogicStepKindOf(element);
        if (kind == nullptr)
            continue;
        ChangeNamesIn(element, std::span(&kind->What, 1), change);
        ChangeNamesIn(element, kind->Members, change);
        ChangeNamesIn(element, std::span(&kLogicNextMember, 1), change);
    }
}

void ChangeNamesInState(JsonValue& state, const ChangeName& change)
{
    for (const std::string_view list : { kLogicFlowSteps, kLogicStateHolds, kLogicStateExits })
        ChangeNamesInList(state, list, change);
}

// A value reads by a member of its own ("slot": "gate"). Arguments are values by names that only look like one.
void ReplaceInValues(JsonValue& value, std::string_view member, std::string_view from, std::string_view to)
{
    if (value.IsArray())
        for (JsonValue& element : value.AsArray())
            ReplaceInValues(element, member, from, to);
    if (!value.IsObject())
        return;
    for (auto& [name, held] : value.AsObject())
        if (name == "arguments" && held.IsObject())
            for (auto& [argument, given] : held.AsObject())
                ReplaceInValues(given, member, from, to);
        else if (name == member && held.IsString() && held.AsString() == from)
            held = JsonValue(std::string(to));
        else if (name != "const" || member == "param")
            ReplaceInValues(held, member, from, to);
}
} // namespace

void ReplaceLogicReferences(JsonValue& where, LogicReferenceKind kind, std::string_view from, std::string_view to)
{
    const ChangeName rename = [&](LogicMemberForm form, JsonValue& name) {
        if (Names(form, kind) && name.AsString() == from)
            name = JsonValue(std::string(to));
        return true;
    };
    if (JsonValue* states = FindMember(where, "states"); states != nullptr && states->IsArray())
    {
        for (JsonValue& state : states->AsArray())
            ChangeNamesInState(state, rename);
        if (kind == LogicReferenceKind::State && ReadMemberString(where, "start") == from)
            SetMember(where, "start", JsonValue(std::string(to)));
    }
    else
        ChangeNamesInState(where, rename);
    if (const std::string_view member = ValueMemberOf(kind); !member.empty())
        ReplaceInValues(where, member, from, to);
}

void LeadPastLogicStep(JsonValue& state, std::string_view key, std::string_view next)
{
    ChangeNamesInState(state, [&](LogicMemberForm form, JsonValue& name) {
        if (form != LogicMemberForm::Exit || name.AsString() != key)
            return true;
        name = JsonValue(std::string(next));
        return !next.empty();
    });
}
