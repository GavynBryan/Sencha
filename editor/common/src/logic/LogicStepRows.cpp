#include "logic/LogicStepRows.h"

#include "data/JsonObjectEdit.h"
#include "logic/LogicExitRows.h"
#include "logic/LogicMemberRows.h"
#include "properties/SettingProperties.h"

#include <core/json/JsonStringify.h>

namespace
{
constexpr LogicStepMember kNextMember{ .Name = "next", .Form = LogicMemberForm::Exit, .Label = "Then" };

std::vector<LogicStepMember> OtherMembersOf(const LogicStepKind& kind, const LogicStepPlace& place)
{
    std::vector<LogicStepMember> members(kind.Members.begin(), kind.Members.end());
    if (place.Exits.Spelling == LogicStepSpelling::Keys && kind.Part != LogicStepPart::Finish)
        members.push_back(kNextMember);
    return members;
}

// Calls `use` with the members of `step`; false for a step of no known kind.
template <typename Use>
bool WithMembersOf(const LogicStepKind* kind, const LogicStepPlace& place, Use&& use)
{
    if (kind == nullptr)
        return false;
    const std::vector<LogicStepMember> others = OtherMembersOf(*kind, place);
    const AuthoringNames names = NamesWithAnswersAt(place.Names, place.Steps, place.Key);
    return use(LogicMembers{ .What = &kind->What, .Others = others, .Place = place, .Names = names });
}
} // namespace

std::string LogicStepTitle(const JsonValue& step, const AuthoringNames& names)
{
    const LogicStepKind* kind = LogicStepKindOf(step);
    if (kind == nullptr)
        return "Not a step";
    if (kind->What.Form != LogicMemberForm::Verb && kind->What.Form != LogicMemberForm::Lease)
        return std::string(kind->What.Label);
    const std::string name = ReadMemberString(step, kind->What.Name);
    const VerbDefinition* verb = names.Verb(name);
    return verb != nullptr && !verb->DisplayName.empty() ? verb->DisplayName : name;
}

std::vector<const LogicStepKind*> LogicStepKindsAt(const LogicStepPlace& place)
{
    std::vector<const LogicStepKind*> kinds;
    for (const LogicStepKind* kind : LogicStepKinds())
        if (kind->InCommands || place.Exits.Spelling == LogicStepSpelling::Keys)
            kinds.push_back(kind);
    return kinds;
}

void AppendLogicStepRows(const std::string& key, const JsonValue& step, const LogicStepPlace& place, PropertyNode& into)
{
    const bool known = WithMembersOf(LogicStepKindOf(step), place, [&](const LogicMembers& members) {
        AppendLogicMemberRows(key, step, members, into);
        return true;
    });
    if (!known)
        into.Children.push_back(NoteProperty(key + ".unknown", "Not a step", JsonStringify(step)));
}

bool SetLogicStepValue(JsonValue& step, const LogicStepPlace& place, std::string_view key, std::string_view value)
{
    return WithMembersOf(LogicStepKindOf(step), place, [&](const LogicMembers& members) {
        return SetLogicMember(step, members, key, value);
    });
}

bool ActOnLogicStep(JsonValue& step, const LogicStepPlace& place, std::string_view key, std::string_view verb,
                    std::string_view choice)
{
    return WithMembersOf(LogicStepKindOf(step), place, [&](const LogicMembers& members) {
        return ActOnLogicMember(step, members, key, verb, choice);
    });
}

void StartLogicStep(JsonValue& step, const LogicStepKind& kind, const LogicStepPlace& place)
{
    (void)WithMembersOf(&kind, place, [&](const LogicMembers& members) {
        StartLogicMembers(step, members);
        return true;
    });
}
