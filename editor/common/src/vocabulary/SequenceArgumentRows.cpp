#include "vocabulary/SequenceArgumentRows.h"

#include "data/JsonObjectEdit.h"
#include "properties/EntityReferenceProperty.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredConstantText.h"

#include <authored/AuthoredComparison.h>
#include <authored/AuthoredSchema.h>
#include <core/identity/Id.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace
{
constexpr std::string_view kWorldFrame = "World";

enum class ValueSource : std::uint8_t
{
    Unset,
    Constant,
    Port,
    Query,
    Entity,
    Result,
};

constexpr std::array<std::pair<ValueSource, std::string_view>, 6> kSourceNames{ {
    { ValueSource::Unset, "Unset" },
    { ValueSource::Constant, "Constant" },
    { ValueSource::Port, "Port" },
    { ValueSource::Query, "Query" },
    { ValueSource::Entity, "Entity" },
    { ValueSource::Result, "Result of" },
} };

std::string_view SourceName(ValueSource source)
{
    return std::ranges::find(kSourceNames, source, &std::pair<ValueSource, std::string_view>::first)->second;
}

ValueSource SourceOf(const JsonValue* value)
{
    if (value == nullptr || value->IsNull())
        return ValueSource::Unset;
    if (FindMember(*value, "port") != nullptr)
        return ValueSource::Port;
    if (FindMember(*value, "query") != nullptr)
        return ValueSource::Query;
    if (FindMember(*value, "entity") != nullptr)
        return ValueSource::Entity;
    if (FindMember(*value, "result") != nullptr)
        return ValueSource::Result;
    return ValueSource::Constant;
}

std::vector<SequenceReading> ReadingsFrom(ValueSource source, const SequenceValueSources& sources)
{
    switch (source)
    {
    case ValueSource::Port: return PortReadings(sources.Vocabulary);
    case ValueSource::Query: return QueryReadings(sources.Vocabulary);
    case ValueSource::Result: return ResultReadings(sources.Results);
    default: return {};
    }
}

// What a value for `field` may read from `source`.
std::vector<SequenceReading> FittingFrom(ValueSource source, const DataFieldSchema& field,
                                         const SequenceValueSources& sources)
{
    std::vector<SequenceReading> readings = ReadingsFrom(source, sources);
    std::erase_if(readings, [&](const SequenceReading& reading) {
        return sources.ForComparison
            ? !AuthoredComparisonRefusal(field, AuthoredCompare::Equals, reading.Field).empty()
            : !AuthoredFieldTakes(field, reading.Field);
    });
    return readings;
}

std::vector<std::string_view> SourcesFor(const DataFieldSchema& field, const SequenceValueSources& sources, bool absent)
{
    const bool entity = UnwrapDataField(field).Kind == DataFieldKind::Entity;
    std::vector<std::string_view> names;
    const auto offer = [&names](bool offered, ValueSource source) {
        if (offered)
            names.push_back(SourceName(source));
    };
    offer(!field.Required || absent, ValueSource::Unset);
    offer(!entity, ValueSource::Constant);
    offer(!FittingFrom(ValueSource::Port, field, sources).empty(), ValueSource::Port);
    offer(!FittingFrom(ValueSource::Query, field, sources).empty(), ValueSource::Query);
    offer(entity, ValueSource::Entity);
    offer(!FittingFrom(ValueSource::Result, field, sources).empty(), ValueSource::Result);
    return names;
}

JsonValue Named(std::string_view member, std::string_view name)
{
    return JsonValue(JsonValue::Object{ { std::string(member), JsonValue(std::string(name)) } });
}

// `value` in place of `current`, turned and scaled as that was.
JsonValue WithModifiersOf(const JsonValue& current, JsonValue value)
{
    for (const std::string_view modifier : { "frame", "scale" })
        if (const JsonValue* given = FindMember(current, modifier))
            SetMember(value, modifier, *given);
    return value;
}

PropertyNode PlacedEntityRow(const std::string& key, const DataFieldSchema& field, const JsonValue& value)
{
    PropertyNode entity = EntityReferenceProperty(key, "Entity", ReadMemberString(value, "entity"), "None",
                                                  "A placed entity, wherever in the world it is.");
    // Nothing runs without what it requires, so that is never cleared.
    if (field.Required)
        std::erase_if(entity.Descriptor.Verbs,
                      [](const PropertyVerb& verb) { return verb.Id == EntityReferenceVerbs::Clear; });
    return entity;
}

PropertyNode ConstantRow(const std::string& key, const DataFieldSchema& shown, const JsonValue& value)
{
    const std::string text = AuthoredConstantText(value);
    if (shown.Kind == DataFieldKind::Enum && !shown.EnumChoices.empty())
    {
        std::vector<std::string_view> choices;
        for (const DataEnumChoice& choice : shown.EnumChoices)
            choices.push_back(choice.Value);
        return SequenceChoice(key, "Value", std::move(choices), text);
    }
    PropertyNode constant = TextProperty(key, "Value", text);
    if (shown.Kind == DataFieldKind::DataAssetRef)
    {
        constant.Descriptor.Kind = PropertyKind::Asset;
        constant.Descriptor.Asset = AssetType::Data;
    }
    return constant;
}

PropertyNode FrameRow(const std::string& key, const JsonValue& value, std::span<const SequencePort> ports)
{
    std::vector<std::string_view> frames = SequencePortsOfKind(ports, DataFieldKind::Entity);
    frames.insert(frames.begin(), kWorldFrame);
    const std::string frame = ReadMemberString(value, "frame");
    return SequenceChoice(key, "In the frame of", std::move(frames), frame.empty() ? kWorldFrame : frame,
                          "A direction given in an entity's frame turns with it.");
}

std::optional<JsonValue> StartedFrom(std::string_view sourceName, const DataFieldSchema& field,
                                     const SequenceValueSources& sources)
{
    const auto source =
        std::ranges::find(kSourceNames, sourceName, &std::pair<ValueSource, std::string_view>::second);
    if (source == kSourceNames.end())
        return std::nullopt;
    switch (source->first)
    {
    case ValueSource::Unset: return JsonValue();
    case ValueSource::Constant: return DefaultAuthoredConstant(field);
    case ValueSource::Entity: return Named("entity", {});
    default: break;
    }
    const std::vector<SequenceReading> fitting = FittingFrom(source->first, field, sources);
    return fitting.empty() ? std::nullopt : std::optional(StartingReading(fitting.front(), sources.Vocabulary));
}

std::optional<JsonValue> ReadingNamed(std::string_view name, const DataFieldSchema& field, const JsonValue& current,
                                      const SequenceValueSources& sources)
{
    const std::vector<SequenceReading> fitting = FittingFrom(SourceOf(&current), field, sources);
    const auto chosen = std::ranges::find(fitting, name, &SequenceReading::Name);
    return chosen != fitting.end()
        ? std::optional(WithModifiersOf(current, StartingReading(*chosen, sources.Vocabulary)))
        : std::nullopt;
}

std::optional<JsonValue> InFrame(const JsonValue& current, std::string_view frame, std::span<const SequencePort> ports)
{
    const std::vector<std::string_view> frames = SequencePortsOfKind(ports, DataFieldKind::Entity);
    JsonValue framed = current;
    if (frame == kWorldFrame)
        EraseMember(framed, "frame");
    else if (std::ranges::find(frames, frame) != frames.end())
        SetMember(framed, "frame", JsonValue(std::string(frame)));
    else
        return std::nullopt;
    return framed;
}

std::optional<JsonValue> PlacedEntityNamed(const DataFieldSchema& field, std::string_view identity)
{
    // Cleared, a value it may go without is unset; one it requires is refused.
    if (identity.empty())
        return field.Required ? std::nullopt : std::optional<JsonValue>(JsonValue());
    return PersistentEntityIdFromString(identity).has_value() ? std::optional(Named("entity", identity)) : std::nullopt;
}

std::optional<JsonValue> ConstantTyped(const DataFieldSchema& field, const JsonValue& current, std::string_view text)
{
    std::optional<JsonValue> constant = AuthoredConstantFromText(field, text);
    return constant ? std::optional(WithModifiersOf(current, std::move(*constant))) : std::nullopt;
}

std::optional<JsonValue> AskedWith(const JsonValue& current, std::string_view argument, std::string_view value,
                                   const SequenceValueSources& sources)
{
    const AuthoredQueryDefinition* query = sources.Vocabulary.Query(ReadMemberString(current, "query"));
    JsonValue asked = current;
    const bool set = query != nullptr
        && SetSequenceArgument(asked, query->Arguments, argument, value,
                               { .Vocabulary = sources.Vocabulary, .Results = sources.Results });
    return set ? std::optional(std::move(asked)) : std::nullopt;
}

// The row that picks which port, query or result a value reads, and what a query is asked with.
void AppendReadingRows(const std::string& key, ValueSource source, const DataFieldSchema& field, const JsonValue& value,
                       const SequenceValueSources& sources, PropertyNode& into)
{
    const bool result = source == ValueSource::Result;
    const std::vector<SequenceReading> fitting = FittingFrom(source, field, sources);
    into.Children.push_back(SequenceChoice(key + ".value", result ? "Result" : std::string(SourceName(source)),
                                           SequenceReadingNames(fitting), SequenceReadingName(value),
                                           result ? "What an earlier command of this run answered." : ""));
    if (const AuthoredQueryDefinition* query = sources.Vocabulary.Query(ReadMemberString(value, "query")))
        AppendArgumentRows(key, query->Arguments, FindMember(value, "arguments"),
                           { .Vocabulary = sources.Vocabulary, .Results = sources.Results }, into);
}
} // namespace

std::vector<std::string_view> SequencePortsOfKind(std::span<const SequencePort> ports, DataFieldKind kind)
{
    std::vector<std::string_view> names;
    for (const SequencePort& port : ports)
        if (port.Kind == kind)
            names.push_back(port.Name);
    return names;
}

std::string_view StartingPortOf(std::span<const std::string_view> fitting, std::string_view preferred)
{
    return std::ranges::find(fitting, preferred) != fitting.end() ? preferred : fitting.front();
}

PropertyNode SequenceChoice(std::string key, std::string label, std::vector<std::string_view> options,
                            std::string_view current, std::string tooltip)
{
    auto found = std::ranges::find(options, current);
    if (found == options.end())
        found = options.insert(options.end(), current);
    const auto index = static_cast<std::size_t>(found - options.begin());
    return ChoiceProperty(std::move(key), std::move(label), options, index, std::move(tooltip));
}

PropertyNode SequenceValueRow(const std::string& key, const DataFieldSchema& field, const JsonValue* value,
                              const SequenceValueSources& sources)
{
    PropertyNode row = GroupProperty(key, field.DisplayName.empty() ? field.Key : field.DisplayName);
    row.Descriptor.Tooltip = field.Summary;
    const ValueSource source = SourceOf(value);
    row.Children.push_back(
        SequenceChoice(key + ".source", "From", SourcesFor(field, sources, value == nullptr), SourceName(source)));
    if (source == ValueSource::Unset)
        return row;
    const DataFieldSchema& shown = UnwrapDataField(field);
    if (source == ValueSource::Constant)
        row.Children.push_back(ConstantRow(key + ".value", shown, *value));
    else if (source == ValueSource::Entity)
        row.Children.push_back(PlacedEntityRow(key + ".value", field, *value));
    else
        AppendReadingRows(key, source, field, *value, sources, row);
    if (IsVector3Field(shown))
        row.Children.push_back(FrameRow(key + ".frame", *value, sources.Vocabulary.Ports));
    return row;
}

std::optional<JsonValue> EditedSequenceValue(const DataFieldSchema& field, const JsonValue* current,
                                             std::string_view part, std::string_view value,
                                             const SequenceValueSources& sources)
{
    constexpr std::string_view kArgument = "arg.";
    if (part == "source")
        return StartedFrom(value, field, sources);
    // Typed where nothing is given yet, it is a constant.
    if (current == nullptr)
        return part == "value" && UnwrapDataField(field).Kind != DataFieldKind::Entity
            ? AuthoredConstantFromText(field, value)
            : std::nullopt;
    if (part == "frame")
        return InFrame(*current, value, sources.Vocabulary.Ports);
    if (part.starts_with(kArgument))
        return AskedWith(*current, part.substr(kArgument.size()), value, sources);
    if (part != "value")
        return std::nullopt;
    switch (SourceOf(current))
    {
    case ValueSource::Unset: return std::nullopt;
    case ValueSource::Constant: return ConstantTyped(field, *current, value);
    case ValueSource::Entity: return PlacedEntityNamed(field, value);
    default: return ReadingNamed(value, field, *current, sources);
    }
}

void AppendArgumentRows(const std::string& prefix, const DataFieldSchema& contract, const JsonValue* arguments,
                        const SequenceValueSources& sources, PropertyNode& into)
{
    for (const DataFieldSchema& field : contract.Children)
        into.Children.push_back(SequenceValueRow(std::format("{}.arg.{}", prefix, field.Key), field,
                                                 arguments != nullptr ? FindMember(*arguments, field.Key) : nullptr,
                                                 sources));
}

bool SetSequenceArgument(JsonValue& call, const DataFieldSchema& contract, std::string_view key, std::string_view value,
                         const SequenceValueSources& sources)
{
    const std::size_t dot = key.find('.');
    if (dot == std::string_view::npos)
        return false;
    const std::string_view name = key.substr(0, dot);
    const auto field = std::ranges::find(contract.Children, name, &DataFieldSchema::Key);
    if (field == contract.Children.end())
        return false;
    if (const JsonValue* given = FindMember(call, "arguments"); given == nullptr || !given->IsObject())
        SetMember(call, "arguments", JsonValue(JsonValue::Object{}));
    JsonValue& arguments = *FindMember(call, "arguments");
    const std::optional<JsonValue> edited =
        EditedSequenceValue(*field, FindMember(arguments, name), key.substr(dot + 1), value, sources);
    if (!edited)
        return false;
    if (edited->IsNull())
        EraseMember(arguments, name);
    else
        SetMember(arguments, name, *edited);
    return true;
}

std::optional<JsonValue> StartingSequenceValue(const DataFieldSchema& field, const VerbSequenceVocabulary& vocabulary)
{
    if (UnwrapDataField(field).Kind != DataFieldKind::Entity)
        return DefaultAuthoredConstant(field);
    const std::vector<std::string_view> entities = SequencePortsOfKind(vocabulary.Ports, DataFieldKind::Entity);
    return entities.empty() ? std::nullopt
                            : std::optional(Named("port", StartingPortOf(entities, vocabulary.StartingPort)));
}

JsonValue StartingArguments(const DataFieldSchema& contract, const VerbSequenceVocabulary& vocabulary)
{
    JsonValue::Object arguments;
    for (const DataFieldSchema& field : contract.Children)
        if (std::optional<JsonValue> value =
                field.Required ? StartingSequenceValue(field, vocabulary) : std::nullopt)
            arguments.emplace_back(field.Key, std::move(*value));
    return JsonValue(std::move(arguments));
}

JsonValue StartingReading(const SequenceReading& reading, const VerbSequenceVocabulary& vocabulary)
{
    JsonValue value = reading.Value;
    if (const AuthoredQueryDefinition* query = vocabulary.Query(ReadMemberString(value, "query")))
        SetMember(value, "arguments", StartingArguments(query->Arguments, vocabulary));
    return value;
}
