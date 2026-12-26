#include "vocabulary/VerbSequenceRows.h"

#include "data/DataArrayEdit.h"
#include "json/JsonObjectEdit.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "vocabulary/SequenceArgumentRows.h"
#include "vocabulary/SequenceConditionRows.h"

#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace
{
constexpr std::array<std::string_view, 2> kFailurePolicies = { "Continue", "Stop" };

std::vector<NamedSequenceResult> EarlierResults(const JsonValue& commands, const VerbSequenceVocabulary& vocabulary,
                                                std::size_t index)
{
    std::vector<NamedSequenceResult> results;
    for (std::size_t i = 0; i < index && i < commands.AsArray().size(); ++i)
    {
        const JsonValue& command = commands.AsArray()[i];
        const JsonValue* as = FindMember(command, "as");
        const VerbDefinition* verb = vocabulary.Verb(ReadMemberString(command, "verb"));
        if (as != nullptr && as->IsString() && verb != nullptr && verb->Result.has_value())
            results.push_back({ as->AsString(), &*verb->Result });
    }
    return results;
}

std::string VerbSummary(const VerbDefinition& verb)
{
    std::string summary = verb.Description;
    if (!verb.Refusals.empty())
    {
        summary += "\nMay refuse: ";
        for (std::size_t i = 0; i < verb.Refusals.size(); ++i)
            summary += (i == 0 ? "" : ", ") + verb.Refusals[i].Name;
    }
    if (verb.Result.has_value())
        summary += std::format("\nAnswers: {}", DataFieldKindName(UnwrapDataField(*verb.Result).Kind));
    return summary;
}

std::vector<const VerbDefinition*> InstantVerbs(const VerbSequenceVocabulary& vocabulary)
{
    std::vector<const VerbDefinition*> verbs;
    if (vocabulary.Verbs != nullptr)
        for (const VerbId id : vocabulary.Verbs->Live())
            if (const VerbDefinition* verb = vocabulary.Verbs->Get(id); verb->Kind == VerbKind::Instant)
                verbs.push_back(verb);
    return verbs;
}

PropertyNode CommandRow(const JsonValue& commands, std::size_t index, const VerbSequenceVocabulary& vocabulary)
{
    const JsonValue& command = commands.AsArray()[index];
    const std::string prefix = std::format("k{}", index);
    const std::string name = ReadMemberString(command, "verb");
    const VerbDefinition* verb = vocabulary.Verb(name);
    PropertyNode row = GroupProperty(
        prefix, std::format("{}. {}", index + 1, verb != nullptr && !verb->DisplayName.empty() ? verb->DisplayName : name));
    std::vector<std::string_view> verbs;
    for (const VerbDefinition* instant : InstantVerbs(vocabulary))
        verbs.push_back(instant->Name);
    row.Children.push_back(SequenceChoice(prefix + ".verb", "Verb", std::move(verbs), name,
                                          verb != nullptr ? verb->Description : std::string("Not declared here.")));
    row.Children.push_back(ChoiceProperty(prefix + ".on_failure", "If it fails", kFailurePolicies,
                                          ReadMemberString(command, "on_failure") == "stop" ? 1 : 0,
                                          "Continue runs the commands after it; Stop ends this activation."));
    if (verb != nullptr)
    {
        row.Descriptor.Tooltip = VerbSummary(*verb);
        if (verb->Result.has_value())
            row.Children.push_back(TextProperty(prefix + ".as", "Name its result", ReadMemberString(command, "as"),
                                                "A later command of this run reads it as \"Result of\"; empty names "
                                                "nothing."));
        AppendArgumentRows(prefix, verb->Arguments, FindMember(command, "arguments"),
                           { .Vocabulary = vocabulary, .Results = EarlierResults(commands, vocabulary, index) }, row);
    }
    AppendMoveVerbs(row.Descriptor.Verbs, index, commands.AsArray().size());
    row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
    return row;
}

PropertyNode CommandListRow(const JsonValue* commands, const VerbSequenceVocabulary& vocabulary)
{
    PropertyNode then = GroupProperty("commands", "Then");
    then.Descriptor.Tooltip = "Run in order, each a verb.";
    PropertyVerb add{ .Id = "add", .Label = "Add Command" };
    for (const VerbDefinition* verb : InstantVerbs(vocabulary))
    {
        add.Choices.push_back(verb->Name);
        add.ChoiceNotes.push_back(verb->Description);
    }
    then.Descriptor.Verbs.push_back(std::move(add));
    if (commands != nullptr && commands->IsArray())
        for (std::size_t i = 0; i < commands->AsArray().size(); ++i)
            then.Children.push_back(CommandRow(*commands, i, vocabulary));
    return then;
}

JsonValue& ListOf(JsonValue& sequence, std::string_view list)
{
    if (!sequence.IsObject())
        sequence = JsonValue(JsonValue::Object{});
    if (JsonValue* found = FindMember(sequence, list); found == nullptr || !found->IsArray())
        SetMember(sequence, list, JsonValue(JsonValue::Array{}));
    return *FindMember(sequence, list);
}

bool SetVerb(JsonValue& command, const VerbSequenceVocabulary& vocabulary, std::string_view name)
{
    const VerbDefinition* verb = vocabulary.Verb(name);
    if (verb == nullptr)
        return false;
    // What the old verb was given and the new one also takes is kept.
    JsonValue arguments = StartingArguments(verb->Arguments, vocabulary);
    for (const DataFieldSchema& field : verb->Arguments.Children)
        if (const JsonValue* given = FindMember(command, "arguments"))
            if (const JsonValue* kept = FindMember(*given, field.Key))
                SetMember(arguments, field.Key, *kept);
    SetMember(command, "verb", JsonValue(std::string(name)));
    SetMember(command, "arguments", std::move(arguments));
    return true;
}

bool SetResultName(JsonValue& command, const VerbSequenceVocabulary& vocabulary, std::string_view name)
{
    const VerbDefinition* verb = vocabulary.Verb(ReadMemberString(command, "verb"));
    if (verb == nullptr || !verb->Result.has_value())
        return false;
    if (name.find_first_not_of(' ') == std::string_view::npos)
        EraseMember(command, "as");
    else
        SetMember(command, "as", JsonValue(std::string(name)));
    return true;
}

bool SetFailurePolicy(JsonValue& command, std::string_view policy)
{
    const bool stops = policy == kFailurePolicies[1];
    if (!stops && policy != kFailurePolicies[0])
        return false;
    if (stops)
        SetMember(command, "on_failure", JsonValue(std::string("stop")));
    else
        EraseMember(command, "on_failure");
    return true;
}

bool SetCommandValue(JsonValue& commands, const PropertyKeyIndex& entry, const VerbSequenceVocabulary& vocabulary,
                     std::string_view value)
{
    constexpr std::string_view kArgument = "arg.";
    if (entry.Index >= commands.AsArray().size())
        return false;
    JsonValue& command = commands.AsArray()[entry.Index];
    if (entry.Rest == "verb")
        return SetVerb(command, vocabulary, value);
    if (entry.Rest == "as")
        return SetResultName(command, vocabulary, value);
    if (entry.Rest == "on_failure")
        return SetFailurePolicy(command, value);
    const VerbDefinition* verb = vocabulary.Verb(ReadMemberString(command, "verb"));
    return verb != nullptr && entry.Rest.starts_with(kArgument)
        && SetSequenceArgument(command, verb->Arguments, entry.Rest.substr(kArgument.size()), value,
                               { .Vocabulary = vocabulary, .Results = EarlierResults(commands, vocabulary, entry.Index) });
}

bool AddCommand(JsonValue& commands, const VerbSequenceVocabulary& vocabulary, std::string_view name)
{
    const VerbDefinition* added = vocabulary.Verb(name);
    if (added == nullptr || added->Kind != VerbKind::Instant)
        return false;
    commands.AsArray().push_back(JsonValue(JsonValue::Object{
        { "verb", JsonValue(std::string(name)) },
        { "arguments", StartingArguments(added->Arguments, vocabulary) } }));
    return true;
}

bool ActOnCommand(JsonValue& commands, const PropertyKeyIndex& entry, std::string_view verb)
{
    const int places = MoveVerbPlaces(verb);
    if (!entry.Rest.empty() || (verb != "remove" && places == 0))
        return false;
    const DataArrayEditResult result = places != 0 ? MoveDataArrayElement(commands, entry.Index, places)
                                                   : DeleteDataArrayElement(commands, entry.Index);
    return result == DataArrayEditResult::Applied;
}
} // namespace

std::vector<PropertyNode> VerbSequenceRows(const JsonValue& sequence, const VerbSequenceVocabulary& vocabulary,
                                           std::span<const std::string> problems)
{
    std::vector<PropertyNode> rows{ ConditionListRow(FindMember(sequence, "conditions"), vocabulary),
                                    CommandListRow(FindMember(sequence, "commands"), vocabulary) };
    if (!problems.empty())
    {
        PropertyNode notes = GroupProperty("problems", std::format("Problems ({})", problems.size()));
        for (std::size_t i = 0; i < problems.size(); ++i)
            notes.Children.push_back(NoteProperty(std::format("problem{}", i), "", problems[i]));
        rows.push_back(std::move(notes));
    }
    return rows;
}

std::optional<JsonValue> SetVerbSequenceValue(const JsonValue& sequence, const VerbSequenceVocabulary& vocabulary,
                                              std::string_view key, std::string_view value)
{
    JsonValue edited = sequence;
    const std::optional<PropertyKeyIndex> command = ParsePropertyKeyIndex(key, "k");
    const bool set = command ? SetCommandValue(ListOf(edited, "commands"), *command, vocabulary, value)
                             : SetConditionValue(ListOf(edited, "conditions"), vocabulary, key, value);
    return set ? std::optional(std::move(edited)) : std::nullopt;
}

std::optional<JsonValue> ActOnVerbSequence(const JsonValue& sequence, const VerbSequenceVocabulary& vocabulary,
                                           std::string_view key, std::string_view verb, std::string_view choice)
{
    JsonValue edited = sequence;
    bool done = false;
    if (key == "commands")
        done = verb == "add" && AddCommand(ListOf(edited, key), vocabulary, choice);
    else if (const std::optional<PropertyKeyIndex> command = ParsePropertyKeyIndex(key, "k"))
        done = ActOnCommand(ListOf(edited, "commands"), *command, verb);
    else
        done = ActOnConditions(ListOf(edited, "conditions"), vocabulary, key == "conditions" ? std::string_view() : key,
                               verb, choice);
    return done ? std::optional(std::move(edited)) : std::nullopt;
}
