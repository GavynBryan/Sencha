#include "logic/LogicMemberRows.h"

#include "logic/LogicMemberForms.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <format>

namespace
{
const LogicMemberRowForm& RowsOf(LogicMemberForm form)
{
    static constexpr std::array kForms = {
        &kMarkRows,     &kToggleRows,   &kNumberRows,       &kChoiceRows, &kTagRows,     &kResultNameRows, &kVerbRows,
        &kLeaseRows,    &kEventRows,    &kGraphRows,        &kFieldsRows, &kMatchesRows, &kValueRows,      &kEntityRows,
        &kSecondsRows,  &kConditionsRows, &kExitRows,       &kStepRows,   &kStateRows,   &kHoldStepRows,   &kVariableRows,
        &kListSlotRows, &kListRows,     &kRefusalExitsRows, &kGraphSettingsRows,
    };
    const auto rows = std::ranges::find(kForms, form, [](const LogicMemberRowForm* each) { return each->Form; });
    assert(rows != kForms.end());
    return **rows;
}

// The members of a list's element with no name are the element itself, and so is their key.
std::string MemberKey(const std::string& key, const LogicStepMember& member)
{
    return member.Name.empty() ? key : std::format("{}.{}", key, member.Name);
}

const LogicStepMember* MemberNamed(const LogicMembers& members, std::string_view name)
{
    if (members.What != nullptr && members.What->Name == name)
        return members.What;
    const auto found = std::ranges::find(members.Others, name, &LogicStepMember::Name);
    return found != members.Others.end() ? &*found : nullptr;
}

struct MemberKeyParts
{
    const LogicStepMember* Member = nullptr;
    std::string_view Part;
};

MemberKeyParts MemberAt(const LogicMembers& members, std::string_view key)
{
    if (const LogicStepMember* alone = MemberNamed(members, {}))
        return { alone, key };
    const std::size_t dot = key.find('.');
    return { MemberNamed(members, key.substr(0, dot)),
             dot != std::string_view::npos ? key.substr(dot + 1) : std::string_view() };
}
} // namespace

void AppendLogicMemberRows(const std::string& key, const JsonValue& owner, const LogicMembers& members,
                           PropertyNode& into)
{
    if (members.What != nullptr)
        RowsOf(members.What->Form).Rows({ *members.What, members, owner, MemberKey(key, *members.What) }, into);
    for (const LogicStepMember& member : members.Others)
        RowsOf(member.Form).Rows({ member, members, owner, MemberKey(key, member) }, into);
}

bool SetLogicMember(JsonValue& owner, const LogicMembers& members, std::string_view key, std::string_view value)
{
    const auto [member, part] = MemberAt(members, key);
    return member != nullptr && RowsOf(member->Form).Set({ *member, members, owner, part }, value);
}

bool ActOnLogicMember(JsonValue& owner, const LogicMembers& members, std::string_view key, std::string_view verb,
                      std::string_view choice)
{
    const auto [member, part] = MemberAt(members, key);
    return member != nullptr && RowsOf(member->Form).Act != nullptr
        && RowsOf(member->Form).Act({ *member, members, owner, part }, verb, choice);
}

void StartLogicMembers(JsonValue& owner, const LogicMembers& members)
{
    const auto start = [&](const LogicStepMember& member) {
        const LogicMemberView view{ member, members, owner, {} };
        if (!view.Stays() || view.Written() != nullptr)
            return;
        const auto starts = RowsOf(member.Form).Starts;
        SetMember(owner, member.Name, starts != nullptr ? starts(view) : TextValue({}));
    };
    if (members.What != nullptr)
        start(*members.What);
    for (const LogicStepMember& member : members.Others)
        start(member);
}
