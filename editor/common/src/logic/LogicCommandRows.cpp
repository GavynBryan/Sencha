#include "logic/LogicCommandRows.h"

#include "data/DataArrayEdit.h"
#include "json/JsonObjectEdit.h"
#include "logic/LogicExitRows.h"
#include "logic/LogicStepRows.h"
#include "logic/LogicStepWords.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"

#include <format>
#include <optional>
#include <utility>

namespace
{
LogicStepPlace PlaceOf(const LogicCommandList& list, std::size_t index)
{
    return { .Names = list.Names,
             .Steps = list.Steps,
             .Key = LogicCommandKey(list.Name, index),
             .Exits = kExitsHoldingCommands };
}

bool AddCommand(JsonValue& commands, const LogicCommandList& list, std::string_view choice)
{
    std::optional<JsonValue> command = NewLogicStep(choice, PlaceOf(list, commands.AsArray().size()));
    if (command)
        commands.AsArray().push_back(std::move(*command));
    return command.has_value();
}

bool ActOnPlace(JsonValue& commands, std::size_t index, std::string_view verb)
{
    if (verb == "remove")
        return DeleteDataArrayElement(commands, index) == DataArrayEditResult::Applied;
    const int places = MoveVerbPlaces(verb);
    return places != 0 && MoveDataArrayElement(commands, index, places) == DataArrayEditResult::Applied;
}

LogicCommandList ListAt(const LogicExitView& exit)
{
    return { .Names = exit.Place.Names, .Steps = exit.Place.Steps, .Name = LogicCommandListAt(exit.Place.Key, exit.Name) };
}

JsonValue CommandsAt(const LogicExitView& exit)
{
    return exit.Written != nullptr && exit.Written->IsArray() ? *exit.Written : JsonValue(JsonValue::Array{});
}

void AppendCommandsAtExit(const LogicExitView& exit, PropertyNode& into)
{
    PropertyNode group = GroupProperty(exit.Key, exit.Label);
    group.Descriptor.Tooltip = exit.Tooltip;
    AppendCommandRows(exit.Key + ".", exit.Written, ListAt(exit), group);
    into.Children.push_back(std::move(group));
}

std::optional<JsonValue> SetAtExit(const LogicExitView& exit, std::string_view part, std::string_view value)
{
    JsonValue commands = CommandsAt(exit);
    return SetCommandValue(commands, ListAt(exit), part, value) ? std::optional(std::move(commands)) : std::nullopt;
}

std::optional<JsonValue> ActAtExit(const LogicExitView& exit, std::string_view part, std::string_view verb,
                                   std::string_view choice)
{
    JsonValue commands = CommandsAt(exit);
    if (!ActOnCommands(commands, ListAt(exit), part, verb, choice))
        return std::nullopt;
    // An exit with nothing to do is left out.
    return commands.AsArray().empty() ? JsonValue() : std::move(commands);
}
} // namespace

const LogicExitRows kExitsHoldingCommands{ .Spelling = LogicStepSpelling::Line, .Append = AppendCommandsAtExit,
                                           .Edited = SetAtExit, .Acted = ActAtExit };

std::vector<LogicStepDesc> LogicCommandSteps(const JsonValue* commands)
{
    std::vector<LogicStepDesc> steps;
    std::vector<AssetRef> assets;
    std::vector<std::string> problems;
    (void)ReadLogicCommands(commands, steps, { assets, problems });
    return steps;
}

void AppendCommandRows(const std::string& prefix, const JsonValue* commands, const LogicCommandList& list,
                       PropertyNode& into)
{
    into.Descriptor.Verbs.push_back(AddLogicStepVerb("add", "Add Command", PlaceOf(list, 0)));
    if (commands == nullptr || !commands->IsArray())
        return;
    const JsonValue::Array& each = commands->AsArray();
    for (std::size_t i = 0; i < each.size(); ++i)
    {
        const std::string key = std::format("{}k{}", prefix, i);
        PropertyNode& row = into.Children.emplace_back(
            GroupProperty(key, std::format("{}. {}", i + 1, LogicStepSentence(each[i], { .Names = list.Names }))));
        AppendLogicStepRows(key, each[i], PlaceOf(list, i), row);
        AppendMoveVerbs(row.Descriptor.Verbs, i, each.size());
        row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
    }
}

bool SetCommandValue(JsonValue& commands, const LogicCommandList& list, std::string_view key, std::string_view value)
{
    const std::optional<PropertyKeyIndex> at = ParsePropertyKeyIndex(key, "k");
    return at && at->Index < commands.AsArray().size()
        && SetLogicStepValue(commands.AsArray()[at->Index], PlaceOf(list, at->Index), at->Rest, value);
}

bool ActOnCommands(JsonValue& commands, const LogicCommandList& list, std::string_view key, std::string_view verb,
                   std::string_view choice)
{
    if (key.empty())
        return verb == "add" && AddCommand(commands, list, choice);
    const std::optional<PropertyKeyIndex> at = ParsePropertyKeyIndex(key, "k");
    if (!at || at->Index >= commands.AsArray().size())
        return false;
    return at->Rest.empty()
        ? ActOnPlace(commands, at->Index, verb)
        : ActOnLogicStep(commands.AsArray()[at->Index], PlaceOf(list, at->Index), at->Rest, verb, choice);
}
