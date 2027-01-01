#include "vocabulary/AuthoredValueRows.h"

#include "json/JsonObjectEdit.h"
#include "properties/EntityReferenceProperty.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredConstantText.h"

#include <authored/AuthoredComparison.h>
#include <authored/AuthoredSchema.h>
#include <core/identity/Id.h>
#include <core/json/JsonEquals.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
// Where a value comes from when it is not read from one of the names' sources.
constexpr std::string_view kUnset = "Unset";
constexpr std::string_view kConstant = "Constant";
constexpr std::string_view kPlacedEntity = "Entity";

constexpr std::string_view kWorldFrame = "World";
constexpr std::string_view kArguments = "arguments";

bool IsUnset(const JsonValue* value)
{
    return value == nullptr || value->IsNull();
}

bool IsPlacedEntity(const JsonValue& value)
{
    return FindMember(value, "entity") != nullptr;
}

std::string_view SourceName(const JsonValue* value)
{
    if (IsUnset(value))
        return kUnset;
    if (const ReadableSourceKind* kind = ReadableSourceKindOf(value))
        return kind->Label;
    return IsPlacedEntity(*value) ? kPlacedEntity : kConstant;
}

// An entity, or several, which no text can say.
bool HoldsEntities(const DataFieldSchema& field)
{
    const DataFieldSchema& whole = UnwrapDataField(field);
    return whole.Kind == DataFieldKind::Entity
        || (whole.Kind == DataFieldKind::Array && !whole.Children.empty() && HoldsEntities(whole.Children.front()));
}

std::vector<ReadableValue> FittingFrom(const ReadableSource* source, const AuthoredValueUse& use)
{
    if (source == nullptr)
        return {};
    const auto fits = [&](const ReadableValue& readable) {
        const DataFieldSchema& read = readable.Field;
        if (use.Compared)
            return AuthoredComparisonRefusal(use.Field, AuthoredCompare::Equals, read).empty();
        if (source->FieldRefuses != nullptr && source->FieldRefuses(readable.Written, use.Field))
            return false;
        const bool numbers = IsNumberKind(UnwrapDataField(use.Field).Kind) && IsNumberKind(read.Kind);
        return AuthoredFieldTakes(use.Field, read) || (source->AnyNumber && numbers);
    };
    std::vector<ReadableValue> fitting = source->Values;
    std::erase_if(fitting, [&](const ReadableValue& readable) { return !fits(readable); });
    return fitting;
}

const ReadableSource* SourceOf(const JsonValue& value, const AuthoringNames& names)
{
    const ReadableSourceKind* kind = ReadableSourceKindOf(&value);
    return kind != nullptr ? names.Source(kind->Member) : nullptr;
}

std::vector<std::string_view> SourcesFor(const AuthoredValueUse& use, bool absent)
{
    std::vector<std::string_view> offered;
    if (!use.Field.Required || absent)
        offered.push_back(kUnset);
    if (!HoldsEntities(use.Field))
        offered.push_back(kConstant);
    for (const ReadableSource& source : use.Names.Sources)
        if (!FittingFrom(&source, use).empty())
            offered.push_back(source.Kind->Label);
    if (use.Names.PlacedEntities && UnwrapDataField(use.Field).Kind == DataFieldKind::Entity)
        offered.push_back(kPlacedEntity);
    return offered;
}

JsonValue PlacedEntity(std::string_view identity)
{
    return JsonValue(JsonValue::Object{ { "entity", JsonValue(std::string(identity)) } });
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

// The row that picks which thing a value reads, and what a query is asked with.
void AppendReadingRows(const std::string& key, const AuthoredValueUse& use, const JsonValue& value, PropertyNode& into)
{
    const ReadableSourceKind& kind = *ReadableSourceKindOf(&value);
    const std::vector<ReadableValue> fitting = FittingFrom(SourceOf(value, use.Names), use);
    into.Children.push_back(OpenChoiceProperty(key + ".value", std::string(kind.Label), ReadableNamesOf(fitting),
                                               ReadableName(fitting, value), std::string(kind.Summary)));
    if (const AuthoredQueryDefinition* query = use.Names.Query(ReadMemberString(value, "query")))
        AppendAuthoredFieldRows(std::format("{}.{}", key, kArguments), query->Arguments, FindMember(value, kArguments),
                                use.Names, into);
}

// The entities a direction can be given in the frame of. A query is not asked for one.
std::vector<ReadableValue> FramesOf(const AuthoringNames& names)
{
    std::vector<ReadableValue> frames = ReadableOfKind(names.Sources, DataFieldKind::Entity);
    std::erase_if(frames, [](const ReadableValue& frame) {
        return FindMember(frame.Written, "query") != nullptr || FindMember(frame.Written, "member") != nullptr;
    });
    return frames;
}

std::string FrameName(const JsonValue& value, std::span<const ReadableValue> frames)
{
    const JsonValue* frame = FindMember(value, "frame");
    return frame != nullptr ? ReadableName(frames, ReadingByName(*frame)) : std::string(kWorldFrame);
}

PropertyNode FrameRow(const std::string& key, const JsonValue& value, const AuthoringNames& names)
{
    const std::vector<ReadableValue> frames = FramesOf(names);
    std::vector<std::string_view> offered = ReadableNamesOf(frames);
    offered.insert(offered.begin(), kWorldFrame);
    return OpenChoiceProperty(key, "In the frame of", std::move(offered), FrameName(value, frames),
                              "A direction given in an entity's frame turns with it.");
}

std::optional<JsonValue> InFrame(const JsonValue& current, std::string_view name, const AuthoringNames& names)
{
    const std::vector<ReadableValue> frames = FramesOf(names);
    const auto frame = std::ranges::find(frames, name, &ReadableValue::Name);
    JsonValue framed = current;
    if (name == kWorldFrame)
        EraseMember(framed, "frame");
    else if (frame != frames.end())
        SetMember(framed, "frame", PortByName(frame->Written));
    else
        return std::nullopt;
    return framed;
}

std::optional<JsonValue> StartedFrom(std::string_view label, const AuthoredValueUse& use)
{
    if (label == kUnset)
        return JsonValue();
    if (label == kConstant)
        return DefaultAuthoredConstant(use.Field);
    if (label == kPlacedEntity)
        return PlacedEntity({});
    const auto source = std::ranges::find_if(
        use.Names.Sources, [label](const ReadableSource& each) { return each.Kind->Label == label; });
    if (source == use.Names.Sources.end())
        return std::nullopt;
    const std::vector<ReadableValue> fitting = FittingFrom(&*source, use);
    return fitting.empty() ? std::nullopt : std::optional(StartingReading(fitting.front(), use.Names));
}

std::optional<JsonValue> ReadingNamed(std::string_view name, const AuthoredValueUse& use, const JsonValue& current)
{
    const std::vector<ReadableValue> fitting = FittingFrom(SourceOf(current, use.Names), use);
    const auto chosen = std::ranges::find(fitting, name, &ReadableValue::Name);
    return chosen != fitting.end()
        ? std::optional(WithModifiersOf(current, StartingReading(*chosen, use.Names)))
        : std::nullopt;
}

std::optional<JsonValue> PlacedEntityNamed(const DataFieldSchema& field, std::string_view identity)
{
    // Cleared, a value it may go without is unset; one it requires is refused.
    if (identity.empty())
        return field.Required ? std::nullopt : std::optional<JsonValue>(JsonValue());
    return PersistentEntityIdFromString(identity).has_value() ? std::optional(PlacedEntity(identity)) : std::nullopt;
}

std::optional<JsonValue> ConstantTyped(const DataFieldSchema& field, const JsonValue* current, std::string_view text)
{
    if (HoldsEntities(field))
        return std::nullopt;
    std::optional<JsonValue> constant = AuthoredConstantFromText(field, text);
    if (!constant || current == nullptr)
        return constant;
    if (JsonEquals(UnwrappedAuthoredConstant(*current), UnwrappedAuthoredConstant(*constant)))
        return *current;
    return WithModifiersOf(*current, std::move(*constant));
}

std::optional<JsonValue> ValueSet(const AuthoredValueUse& use, const JsonValue* current, std::string_view value)
{
    // Typed where nothing is given yet, it is a constant.
    if (current == nullptr)
        return ConstantTyped(use.Field, nullptr, value);
    if (current->IsNull())
        return std::nullopt;
    if (ReadableSourceKindOf(current) != nullptr)
        return ReadingNamed(value, use, *current);
    return IsPlacedEntity(*current) ? PlacedEntityNamed(use.Field, value) : ConstantTyped(use.Field, current, value);
}

std::optional<JsonValue> AskedWith(const JsonValue& current, std::string_view argument, std::string_view value,
                                   const AuthoringNames& names)
{
    const AuthoredQueryDefinition* query = names.Query(ReadMemberString(current, "query"));
    JsonValue asked = current;
    const bool set = query != nullptr && SetAuthoredField(asked, kArguments, query->Arguments, argument, value, names);
    return set ? std::optional(std::move(asked)) : std::nullopt;
}
} // namespace

PropertyNode AuthoredConstantRow(const std::string& key, std::string label, const DataFieldSchema& field,
                                 const JsonValue& value)
{
    const DataFieldSchema& shown = UnwrapDataField(field);
    const std::string text = AuthoredConstantText(value);
    if (shown.Kind == DataFieldKind::Enum && !shown.EnumChoices.empty())
    {
        std::vector<std::string_view> choices;
        for (const DataEnumChoice& choice : shown.EnumChoices)
            choices.push_back(choice.Value);
        return OpenChoiceProperty(key, std::move(label), std::move(choices), text);
    }
    PropertyNode constant = TextProperty(key, std::move(label), text);
    if (shown.Kind == DataFieldKind::DataAssetRef || shown.Kind == DataFieldKind::AssetRef)
    {
        constant.Descriptor.Kind = PropertyKind::Asset;
        constant.Descriptor.Asset =
            shown.Kind == DataFieldKind::DataAssetRef ? AssetType::Data : shown.Reference.AssetTypeFilter;
        constant.Descriptor.DataSubtype = shown.Reference.DataSubtype;
    }
    return constant;
}

PropertyNode AuthoredValueRow(const std::string& key, const AuthoredValueUse& use, const JsonValue* value)
{
    const DataFieldSchema& shown = UnwrapDataField(use.Field);
    PropertyNode row = GroupProperty(key, use.Field.DisplayName.empty() ? use.Field.Key : use.Field.DisplayName);
    row.Descriptor.Tooltip = use.Field.Summary;
    row.Children.push_back(
        OpenChoiceProperty(key + ".source", "From", SourcesFor(use, value == nullptr), SourceName(value)));
    if (IsUnset(value))
        return row;
    if (ReadableSourceKindOf(value) != nullptr)
        AppendReadingRows(key, use, *value, row);
    else if (IsPlacedEntity(*value))
        row.Children.push_back(PlacedEntityRow(key + ".value", use.Field, *value));
    else
        row.Children.push_back(AuthoredConstantRow(key + ".value", "Value", shown, *value));
    if (use.Names.Frames && IsVector3Field(shown))
        row.Children.push_back(FrameRow(key + ".frame", *value, use.Names));
    return row;
}

std::optional<JsonValue> EditedAuthoredValue(const AuthoredValueUse& use, const JsonValue* current,
                                             std::string_view part, std::string_view value)
{
    constexpr std::string_view kArgumentPart = "arguments.";
    if (part == "source" && value == SourceName(current))
        return current != nullptr ? *current : JsonValue();
    if (part == "source")
    {
        const std::vector<std::string_view> offered = SourcesFor(use, current == nullptr);
        return std::ranges::find(offered, value) != offered.end() ? StartedFrom(value, use) : std::nullopt;
    }
    if (part == "value")
        return ValueSet(use, current, value);
    if (current == nullptr)
        return std::nullopt;
    if (part == "frame")
        return InFrame(*current, value, use.Names);
    return part.starts_with(kArgumentPart) ? AskedWith(*current, part.substr(kArgumentPart.size()), value, use.Names)
                                           : std::nullopt;
}

void AppendAuthoredFieldRows(const std::string& key, const DataFieldSchema& contract, const JsonValue* values,
                             const AuthoringNames& names, PropertyNode& into)
{
    for (const DataFieldSchema& field : contract.Children)
        into.Children.push_back(AuthoredValueRow(std::format("{}.{}", key, field.Key),
                                                 { .Field = field, .Names = names },
                                                 values != nullptr ? FindMember(*values, field.Key) : nullptr));
}

bool SetAuthoredFieldIn(JsonValue& values, const DataFieldSchema& contract, std::string_view key,
                        std::string_view value, const AuthoringNames& names)
{
    const std::size_t dot = key.find('.');
    if (dot == std::string_view::npos)
        return false;
    const std::string_view name = key.substr(0, dot);
    const auto field = std::ranges::find(contract.Children, name, &DataFieldSchema::Key);
    if (field == contract.Children.end())
        return false;
    const std::optional<JsonValue> edited = EditedAuthoredValue({ .Field = *field, .Names = names },
                                                                FindMember(values, name), key.substr(dot + 1), value);
    if (!edited)
        return false;
    if (edited->IsNull())
        EraseMember(values, name);
    else
        SetMember(values, name, *edited);
    return true;
}

bool SetAuthoredField(JsonValue& owner, std::string_view member, const DataFieldSchema& contract, std::string_view key,
                      std::string_view value, const AuthoringNames& names)
{
    const JsonValue* written = FindMember(owner, member);
    JsonValue values = written != nullptr && written->IsObject() ? *written : JsonValue(JsonValue::Object{});
    if (!SetAuthoredFieldIn(values, contract, key, value, names))
        return false;
    SetMember(owner, member, std::move(values));
    return true;
}

const ReadableValue* StartingEntity(std::span<const ReadableValue> entities, const AuthoringNames& names)
{
    const auto preferred = std::ranges::find_if(entities, [&](const ReadableValue& entity) {
        return !names.StartsAt.empty() && ReadMemberString(entity.Written, "port") == names.StartsAt;
    });
    return preferred != entities.end() ? &*preferred : entities.empty() ? nullptr : &entities.front();
}

std::optional<JsonValue> StartingAuthoredValue(const DataFieldSchema& field, const AuthoringNames& names)
{
    if (!HoldsEntities(field))
        return DefaultAuthoredConstant(field);
    std::vector<ReadableValue> fitting = EveryReadable(names.Sources);
    std::erase_if(fitting, [&](const ReadableValue& readable) {
        return FindMember(readable.Written, "query") != nullptr || !AuthoredFieldTakes(field, readable.Field);
    });
    const ReadableValue* entity = StartingEntity(fitting, names);
    return entity != nullptr ? std::optional(entity->Written) : std::nullopt;
}

JsonValue StartingAuthoredFields(const DataFieldSchema& contract, const AuthoringNames& names)
{
    JsonValue::Object fields;
    for (const DataFieldSchema& field : contract.Children)
        if (std::optional<JsonValue> value = field.Required ? StartingAuthoredValue(field, names) : std::nullopt)
            fields.emplace_back(field.Key, std::move(*value));
    return JsonValue(std::move(fields));
}

JsonValue StartingReading(const ReadableValue& readable, const AuthoringNames& names)
{
    JsonValue value = readable.Written;
    if (const AuthoredQueryDefinition* query = names.Query(ReadMemberString(value, "query")))
        SetMember(value, kArguments, StartingAuthoredFields(query->Arguments, names));
    return value;
}

JsonValue WithModifiersOf(const JsonValue& current, JsonValue value)
{
    for (const std::string_view modifier : { "frame", "scale" })
        if (const JsonValue* given = FindMember(current, modifier))
            SetMember(value, modifier, *given);
    return value;
}
