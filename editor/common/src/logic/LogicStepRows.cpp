#include "logic/LogicStepRows.h"

#include "data/JsonObjectEdit.h"
#include "logic/LogicExitRows.h"
#include "logic/LogicMemberRows.h"
#include "properties/SettingProperties.h"

#include <core/json/JsonStringify.h>

#include <utility>

namespace
{
bool CanStand(const LogicStepKind& kind, const LogicStepPlace& place)
{
    if (place.Holding)
        return kind.Part == LogicStepPart::Hold;
    return kind.InCommands || place.Exits.Spelling == LogicStepSpelling::Keys;
}

std::optional<VerbKind> VerbsNamedBy(const LogicStepKind& kind)
{
    switch (kind.What.Form)
    {
    case LogicMemberForm::Verb: return VerbKind::Instant;
    case LogicMemberForm::Lease: return VerbKind::Lease;
    default: return std::nullopt;
    }
}

// Calls `use` with the members of `step`; false for a step of no known kind.
template <typename Use>
bool WithMembersOf(const LogicStepKind* kind, const LogicStepPlace& place, Use&& use)
{
    if (kind == nullptr)
        return false;
    const std::vector<LogicStepMember> others = LogicStepMembersAt(*kind, place);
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

std::vector<LogicStepMember> LogicStepMembersAt(const LogicStepKind& kind, const LogicStepPlace& place)
{
    std::vector<LogicStepMember> members(kind.Members.begin(), kind.Members.end());
    if (place.Holding)
        std::erase_if(members, [](const LogicStepMember& member) { return NamesLogicStep(member.Form); });
    else if (place.Exits.Spelling == LogicStepSpelling::Keys && kind.Part != LogicStepPart::Finish)
        members.push_back(kLogicNextMember);
    return members;
}

PropertyVerb AddLogicStepVerb(std::string id, std::string label, const LogicStepPlace& place)
{
    PropertyVerb add{ .Id = std::move(id), .Label = std::move(label) };
    std::vector<VerbKind> verbs;
    for (const LogicStepKind* kind : LogicStepKinds())
        if (const std::optional<VerbKind> named = VerbsNamedBy(*kind); CanStand(*kind, place) && named)
            verbs.push_back(*named);
        else if (CanStand(*kind, place))
        {
            add.Choices.emplace_back(kind->What.Label);
            add.ChoiceNotes.emplace_back(kind->What.Summary);
        }
    for (const VerbKind kind : verbs)
        if (place.Names.Verbs != nullptr)
            for (const VerbId each : place.Names.Verbs->Live())
                if (const VerbDefinition* verb = place.Names.Verbs->Get(each); verb->Kind == kind)
                {
                    add.Choices.push_back(verb->Name);
                    add.ChoiceNotes.push_back(verb->Description);
                }
    return add;
}

std::optional<JsonValue> NewLogicStep(std::string_view choice, const LogicStepPlace& place)
{
    const VerbDefinition* verb = place.Names.Verb(choice);
    for (const LogicStepKind* kind : LogicStepKinds())
    {
        const std::optional<VerbKind> verbs = VerbsNamedBy(*kind);
        const bool chosen = verbs ? verb != nullptr && verb->Kind == *verbs : kind->What.Label == choice;
        if (!chosen || !CanStand(*kind, place))
            continue;
        JsonValue step(JsonValue::Object{});
        (void)WithMembersOf(kind, place, [&](const LogicMembers& members) {
            StartLogicMembers(step, members);
            return true;
        });
        const bool started = !verbs || SetLogicStepValue(step, place, kind->What.Name, choice);
        return started ? std::optional(std::move(step)) : std::nullopt;
    }
    return std::nullopt;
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
