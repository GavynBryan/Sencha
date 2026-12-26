#include "vocabulary/VerbSequenceRows.h"

#include "json/JsonObjectEdit.h"
#include "logic/LogicCommandRows.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredConditionRows.h"

#include <format>
#include <utility>

namespace
{
constexpr std::string_view kConditions = "conditions";
constexpr std::string_view kCommands = "commands";

JsonValue& CommandsIn(JsonValue& sequence)
{
    if (const JsonValue* found = FindMember(sequence, kCommands); found == nullptr || !found->IsArray())
        SetMember(sequence, kCommands, JsonValue(JsonValue::Array{}));
    return *FindMember(sequence, kCommands);
}

PropertyNode CommandListRow(const JsonValue* commands, const AuthoringNames& names)
{
    PropertyNode then = GroupProperty(std::string(kCommands), "Then");
    then.Descriptor.Tooltip = "Run in order.";
    const std::vector<LogicStepDesc> steps = LogicCommandSteps(commands);
    AppendCommandRows({}, commands, { .Names = names, .Steps = steps }, then);
    return then;
}

PropertyNode ProblemsRow(std::span<const std::string> problems)
{
    PropertyNode notes = GroupProperty("problems", std::format("Problems ({})", problems.size()));
    for (std::size_t i = 0; i < problems.size(); ++i)
        notes.Children.push_back(NoteProperty(std::format("problem{}", i), "", problems[i]));
    return notes;
}
} // namespace

std::vector<PropertyNode> VerbSequenceRows(const JsonValue& sequence, const AuthoringNames& names,
                                           std::span<const std::string> problems)
{
    std::vector<PropertyNode> rows{
        AuthoredConditionListRow({ .Key = std::string(kConditions),
                                   .Within = {},
                                   .Label = "Only when",
                                   .Tooltip = "Every condition must hold for the commands to run." },
                                 FindMember(sequence, kConditions), names),
        CommandListRow(FindMember(sequence, kCommands), names)
    };
    if (!problems.empty())
        rows.push_back(ProblemsRow(problems));
    return rows;
}

std::optional<JsonValue> SetVerbSequenceValue(const JsonValue& sequence, const AuthoringNames& names,
                                              std::string_view key, std::string_view value)
{
    JsonValue edited = sequence;
    if (!key.starts_with('k'))
    {
        JsonValue* conditions = FindMember(edited, kConditions);
        return conditions != nullptr && SetAuthoredCondition(*conditions, names, key, value)
            ? std::optional(std::move(edited))
            : std::nullopt;
    }
    JsonValue& commands = CommandsIn(edited);
    const std::vector<LogicStepDesc> steps = LogicCommandSteps(&commands);
    return SetCommandValue(commands, { .Names = names, .Steps = steps }, key, value) ? std::optional(std::move(edited))
                                                                                  : std::nullopt;
}

std::optional<JsonValue> ActOnVerbSequence(const JsonValue& sequence, const AuthoringNames& names, std::string_view key,
                                           std::string_view verb, std::string_view choice)
{
    JsonValue edited = sequence;
    bool done = false;
    if (key == kCommands || key.starts_with('k'))
    {
        JsonValue& commands = CommandsIn(edited);
        const std::vector<LogicStepDesc> steps = LogicCommandSteps(&commands);
        done = ActOnCommands(commands, { .Names = names, .Steps = steps }, key == kCommands ? std::string_view() : key,
                             verb, choice);
    }
    else
        done = ActOnAuthoredConditions(ConditionListIn(edited, kConditions), names,
                                       key == kConditions ? std::string_view() : key, verb, choice);
    return done ? std::optional(std::move(edited)) : std::nullopt;
}
