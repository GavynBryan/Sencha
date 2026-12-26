#pragma once

#include "json/JsonObjectEdit.h"
#include "logic/LogicMemberRows.h"
#include "properties/SettingProperties.h"

#include <core/metadata/DataSchema.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

// How each form of member is laid out and edited, one entry to a form. LogicMemberRows.cpp lists them.

struct LogicMemberView
{
    const LogicStepMember& Member;
    const LogicMembers& Members;
    const JsonValue& Owner;
    std::string Key;

    [[nodiscard]] const JsonValue* Written() const { return FindMember(Owner, Member.Name); }
    [[nodiscard]] std::string Text() const { return ReadMemberString(Owner, Member.Name); }
    [[nodiscard]] std::string Label() const { return std::string(Member.Label); }
    [[nodiscard]] std::string Summary() const { return std::string(Member.Summary); }
    // Whether it has to be there.
    [[nodiscard]] bool Stays() const { return Member.Needed || &Member == Members.What; }
};

struct LogicMemberEdit
{
    const LogicStepMember& Member;
    const LogicMembers& Members;
    JsonValue& Owner;
    // What of the member is edited; empty for the whole of it.
    std::string_view Part;

    [[nodiscard]] LogicMemberView View() const { return { Member, Members, Owner, {} }; }
    // Null takes it away. False for none, and for one that has to be there.
    [[nodiscard]] bool Write(std::optional<JsonValue> value) const
    {
        if (!value || (value->IsNull() && View().Stays()))
            return false;
        if (value->IsNull())
            EraseMember(Owner, Member.Name);
        else
            SetMember(Owner, Member.Name, std::move(*value));
        return true;
    }
};

struct LogicMemberRowForm
{
    LogicMemberForm Form = LogicMemberForm::Mark;
    void (*Rows)(const LogicMemberView& view, PropertyNode& into) = nullptr;
    bool (*Set)(const LogicMemberEdit& edit, std::string_view value) = nullptr;
    // Null for a form no verb is done to.
    bool (*Act)(const LogicMemberEdit& edit, std::string_view verb, std::string_view choice) = nullptr;
    // What one that has to be there starts as; null for an empty name.
    JsonValue (*Starts)(const LogicMemberView& view) = nullptr;
};

[[nodiscard]] inline JsonValue TextValue(std::string_view text)
{
    return JsonValue(std::string(text));
}

// What the verb, event or graph `owner` names takes, as a record. None when it names nothing known.
[[nodiscard]] std::optional<DataFieldSchema> LogicContractOf(const JsonValue& owner, const LogicMembers& members);
// What it answers, for a verb.
[[nodiscard]] bool AnswersNothing(const JsonValue& owner, const LogicMembers& members);
// The variable `owner` names, or null.
[[nodiscard]] const ReadableValue* LogicVariableNamed(const JsonValue& owner, const LogicMembers& members);

extern const LogicMemberRowForm kMarkRows;
extern const LogicMemberRowForm kToggleRows;
extern const LogicMemberRowForm kNumberRows;
extern const LogicMemberRowForm kChoiceRows;
extern const LogicMemberRowForm kTagRows;
extern const LogicMemberRowForm kResultNameRows;
extern const LogicMemberRowForm kVerbRows;
extern const LogicMemberRowForm kLeaseRows;
extern const LogicMemberRowForm kEventRows;
extern const LogicMemberRowForm kGraphRows;
extern const LogicMemberRowForm kGraphSettingsRows;
extern const LogicMemberRowForm kFieldsRows;
extern const LogicMemberRowForm kMatchesRows;
extern const LogicMemberRowForm kValueRows;
extern const LogicMemberRowForm kEntityRows;
extern const LogicMemberRowForm kSecondsRows;
extern const LogicMemberRowForm kConditionsRows;
extern const LogicMemberRowForm kExitRows;
extern const LogicMemberRowForm kRefusalExitsRows;
extern const LogicMemberRowForm kStepRows;
extern const LogicMemberRowForm kHoldStepRows;
extern const LogicMemberRowForm kStateRows;
extern const LogicMemberRowForm kVariableRows;
extern const LogicMemberRowForm kListSlotRows;
extern const LogicMemberRowForm kListRows;
