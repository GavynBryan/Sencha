#include "data/DataProperties.h"

#include "data/ArgumentFields.h"
#include "data/DataArrayEdit.h"
#include "data/DataDocument.h"
#include "data/DataDocumentSet.h"
#include "data/DataInheritance.h"
#include "data/DataPatch.h"
#include "data/DataPath.h"
#include "data/DataSubtypeAuthoring.h"
#include "data/MeasuredNames.h"
#include "data/ParameterRows.h"
#include "data/SliderRange.h"
#include "identity/RandomKey.h"
#include "json/JsonObjectEdit.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/SettingProperties.h"

#include <core/assets/AssetRefCodec.h>
#include <core/composition/Composition.h>
#include <core/json/JsonStringify.h>
#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <optional>

namespace
{
// After a path, keys an optional member's switch rather than its value.
constexpr char kSwitch = '?';

std::string Label(const DataFieldSchema& field)
{
    return field.Units.empty() ? DataFieldDisplayName(field) : std::format("{} ({})", DataFieldDisplayName(field), field.Units);
}

// The field `path` names, read from the schema alone (not unwrapped).
const DataFieldSchema* FieldAt(const DataFieldSchema& root, std::string_view path)
{
    const std::optional<std::vector<DataPathStep>> steps = ParseDataPath(path);
    if (!steps.has_value())
        return nullptr;
    const DataFieldSchema* field = &root;
    for (const DataPathStep& step : *steps)
    {
        const DataFieldSchema& reading = UnwrapDataField(*field);
        field = step.Kind == DataPathStepKind::Member ? FindChild(reading, step.Key)
              : reading.Kind == DataFieldKind::Array  ? DataFieldElement(reading)
                                                      : nullptr;
        if (field == nullptr)
            return nullptr;
    }
    return field;
}

// A place on a map, which moving the element there sets.
bool SetOnMap(const DataFieldSchema& field)
{
    return field.Editor.Widget == "map";
}

std::string ChoiceLabel(const DataEnumChoice& choice)
{
    return choice.DisplayName.empty() ? choice.Value : choice.DisplayName;
}

std::string Text(const JsonValue& value, const DataFieldSchema& field)
{
    switch (field.Kind)
    {
    case DataFieldKind::AssetRef:
    case DataFieldKind::DataAssetRef:
    {
        const std::optional<AssetRef> ref = AssetRefFromJson(value);
        return ref.has_value() ? ref->Path : std::string{};
    }
    case DataFieldKind::Bool:
        return value.IsBool() && value.AsBool() ? "true" : "false";
    case DataFieldKind::Int:
        return value.IsNumber() ? std::format("{}", static_cast<long long>(std::llround(value.AsNumber()))) : "0";
    case DataFieldKind::Float:
        return value.IsNumber() ? std::format("{}", value.AsNumber()) : "0";
    case DataFieldKind::Enum:
    {
        const std::string current = value.IsString() ? value.AsString() : std::string{};
        const auto found = std::ranges::find(field.EnumChoices, current, &DataEnumChoice::Value);
        return found != field.EnumChoices.end() ? ChoiceLabel(*found) : current;
    }
    case DataFieldKind::Vector:
    {
        std::string text;
        if (value.IsArray())
            for (const JsonValue& component : value.AsArray())
                text += std::format("{}{}", text.empty() ? "" : ", ", component.IsNumber() ? component.AsNumber() : 0.0);
        return text;
    }
    default:
        return value.IsString() ? value.AsString() : std::string{};
    }
}

std::optional<JsonValue> Parse(std::string_view text, const DataFieldSchema& field)
{
    switch (field.Kind)
    {
    case DataFieldKind::Bool:
        if (const std::optional<bool> on = ParseToggle(text))
            return JsonValue(*on);
        return std::nullopt;
    case DataFieldKind::Int:
    case DataFieldKind::Float:
    {
        const bool bounded = field.Numeric.Minimum.has_value() && field.Numeric.Maximum.has_value();
        const std::optional<double> number =
            ParseNumber(text, bounded ? *field.Numeric.Minimum : 0.0, bounded ? *field.Numeric.Maximum : -1.0);
        if (!number.has_value())
            return std::nullopt;
        return JsonValue(field.Kind == DataFieldKind::Int ? std::round(*number) : *number);
    }
    case DataFieldKind::Enum:
        for (const DataEnumChoice& choice : field.EnumChoices)
            if (ChoiceLabel(choice) == text || choice.Value == text)
                return JsonValue(choice.Value);
        return std::nullopt;
    case DataFieldKind::Vector:
    {
        const std::optional<std::vector<double>> components = ParseVector(text, std::min<std::uint32_t>(field.VectorLength, 4));
        if (!components.has_value())
            return std::nullopt;
        JsonValue::Array array;
        for (const double component : *components)
            array.emplace_back(component);
        return JsonValue(std::move(array));
    }
    case DataFieldKind::Record:
    case DataFieldKind::Array:
    case DataFieldKind::Optional:
        return std::nullopt;
    default:
        return JsonValue(std::string(text));
    }
}

std::string ElementName(const DataFieldSchema& array)
{
    const DataFieldSchema* element = DataFieldElement(array);
    return element == nullptr || element->DisplayName.empty() ? std::string("Element") : element->DisplayName;
}

std::string ElementLabel(const DataFieldSchema& array, const JsonValue& item, std::string fallback)
{
    if (const JsonValue* title = !array.Editor.TitleKey.empty() && item.IsObject() ? item.Find(array.Editor.TitleKey)
                                                                                   : nullptr;
        title != nullptr && title->IsString() && !title->AsString().empty())
        return title->AsString();
    return fallback;
}

std::string NumberedLabel(const DataFieldSchema& array, std::size_t index)
{
    return std::format("{} {}", ElementName(array), index + 1);
}

PropertyKind KindOf(const DataFieldSchema& field)
{
    switch (field.Kind)
    {
    case DataFieldKind::Bool:         return PropertyKind::Toggle;
    case DataFieldKind::Int:
    case DataFieldKind::Float:        return PropertyKind::Number;
    case DataFieldKind::Enum:         return PropertyKind::Choice;
    case DataFieldKind::Vector:       return PropertyKind::Vector;
    case DataFieldKind::DataAssetRef: return PropertyKind::Asset;
    case DataFieldKind::Record:
    case DataFieldKind::Array:        return PropertyKind::Group;
    default:                          return PropertyKind::Text;
    }
}

const JsonValue* ComposedOf(const DataDocument& document)
{
    return document.CompositionResult() != nullptr && document.ComposedData().IsObject() ? &document.ComposedData()
                                                                                         : nullptr;
}

void OfferRevert(PropertyNode& node)
{
    constexpr std::string_view revert = "revert";
    std::vector<PropertyVerb>& verbs = node.Descriptor.Verbs;
    if (std::ranges::find(verbs, revert, &PropertyVerb::Id) == verbs.end())
        verbs.push_back({ .Id = std::string(revert), .Label = "Revert to inherited" });
}

void Freeze(PropertyNode& node)
{
    node.Descriptor.ReadOnly = true;
    node.Descriptor.Verbs.clear();
    for (PropertyNode& child : node.Children)
        Freeze(child);
}

class Layout
{
public:
    // Without `parameters`, a list of given parameters is laid out as any other list; without
    // `names`, a rule's question is plain text and every way to judge its answer is offered.
    Layout(std::span<const DataValidationError> errors, const DataInheritance* inheritance,
           const DeclaredParameters* parameters, const MeasuredNames* names)
        : Errors(errors)
        , Composing(inheritance)
        , Parameters(parameters)
        , Names(names)
    {
    }

    void Members(std::vector<PropertyNode>& out, const JsonValue& value, const DataFieldSchema& record,
                 const std::string& path) const
    {
        for (const DataFieldSchema& member : record.Children)
        {
            if (SetOnMap(member))
                continue;
            const std::string memberPath = path + "." + member.Key;
            const JsonValue* held = value.IsObject() ? value.Find(member.Key) : nullptr;
            if (held == nullptr && AppendTakenAway(out, member, memberPath))
                continue;
            if (const std::optional<ParameterList> list = ParametersIn(value, member, memberPath))
            {
                PropertyNode settings = ParameterRows(*list, Composing);
                if (!settings.Children.empty())
                    out.push_back(std::move(settings));
                continue;
            }
            if (const std::string problem = UnreadSettings(value, member); !problem.empty())
                out.push_back(NoteProperty(memberPath + ".settings" + kDataProblemSuffix, "Problem", problem));
            if (held == nullptr && !member.Required)
                continue;
            const JsonValue shown = held != nullptr ? *held : CreateDefaultDataValue(member);
            const std::size_t first = out.size();
            Field(out, shown, member, memberPath, Label(member));
            if (!member.Required && first < out.size())
                out[first].Descriptor.Verbs.push_back(
                    { .Id = "remove", .Label = "Remove: back to its default", .Removes = true });
        }
        if (std::ranges::find(DescribedArguments, path) != DescribedArguments.end())
            UndescribedMembers(out, value, record, path);
    }

    void Field(std::vector<PropertyNode>& out, const JsonValue& value, const DataFieldSchema& field,
               const std::string& path, std::string label) const
    {
        if (field.Kind == DataFieldKind::Optional)
        {
            const DataFieldSchema* child = DataFieldElement(field);
            PropertyNode on = ToggleProperty(path + kSwitch, std::move(label), !value.IsNull(), field.Summary);
            Describe(on, field);
            out.push_back(std::move(on));
            if (child != nullptr && !value.IsNull())
                Field(out, value, *child, path, Label(*child));
            return;
        }
        PropertyNode node;
        node.Key = path;
        node.Descriptor.Kind = KindOf(field);
        if (IsVector3Field(field) && field.Editor.Widget == "color")
            node.Descriptor.Kind = PropertyKind::Color;
        node.Descriptor.Label = std::move(label);
        Describe(node, field);
        if (field.Kind == DataFieldKind::Record)
            Record(node, value, field, path);
        else if (field.Kind == DataFieldKind::Array)
            Elements(node, value, field, path);
        else
            Leaf(node, value, field);
        Annotate(node, path);
        out.push_back(std::move(node));
        for (const DataValidationError& error : Errors)
            if (error.Path == path)
                out.push_back(NoteProperty(path + kDataProblemSuffix, "Problem", error.Message));
    }

private:
    static void UndescribedMembers(std::vector<PropertyNode>& out, const JsonValue& value, const DataFieldSchema& record,
                                   const std::string& path)
    {
        if (!value.IsObject())
            return;
        for (const auto& [key, member] : value.AsObject())
        {
            if (FindChild(record, key) != nullptr)
                continue;
            PropertyNode row = NoteProperty(path + "." + key, key, member.IsString() ? member.AsString() : JsonStringify(member));
            row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
            out.push_back(std::move(row));
        }
    }

    // A rule whose question is known, and what it is answered with.
    struct JudgedRule
    {
        std::string Path;
        MeasuredKind Answer = MeasuredKind::Number;
    };

    void Record(PropertyNode& node, const JsonValue& value, const DataFieldSchema& field, const std::string& path) const
    {
        if (const std::optional<DataFieldSchema> described =
                Names != nullptr ? WithArgumentFields(field, value, *Names) : std::nullopt)
        {
            Layout inside = *this;
            inside.DescribedArguments.push_back(std::format("{}.{}", path, kArgumentsKey));
            inside.JudgedMembers(node, value, *described, path);
            return;
        }
        JudgedMembers(node, value, field, path);
    }

    void JudgedMembers(PropertyNode& node, const JsonValue& value, const DataFieldSchema& field,
                       const std::string& path) const
    {
        const std::optional<MeasuredKind> answer = Names != nullptr ? Names->AnswerTo(field, value) : std::nullopt;
        if (!answer)
        {
            MembersAndAdd(node, value, field, path);
            return;
        }
        Layout inside = *this;
        inside.Rule = JudgedRule{ .Path = path, .Answer = *answer };
        inside.MembersAndAdd(node, value, field, path);
        if (const std::string problem = ConsiderationScoreProblem(value, *answer); !problem.empty())
            node.Children.push_back(NoteProperty(path + ".answer" + kDataProblemSuffix, "Problem", "the answer " + problem));
    }

    void MembersAndAdd(PropertyNode& node, const JsonValue& value, const DataFieldSchema& field,
                       const std::string& path) const
    {
        Members(node.Children, value, field, path);
        if (std::vector<std::string> absent = AbsentMembers(value, field, path); !absent.empty())
            node.Descriptor.Verbs.push_back({ .Id = "add", .Label = "Add", .Choices = std::move(absent) });
    }

    // Whether the document takes away the member it inherits at `path`; what it was is then appended.
    bool AppendTakenAway(std::vector<PropertyNode>& out, const DataFieldSchema& member, const std::string& path) const
    {
        if (Composing == nullptr || !Composing->IsRemoved(path))
            return false;
        if (const JsonValue* inherited = Composing->InheritedAt(path))
            RemovedRows(out, *inherited, member, path, Label(member));
        return true;
    }

    // Whether the rule being laid out, if one is, has a use for the member at `path`.
    [[nodiscard]] bool SaysSomething(const std::string& path) const
    {
        return !Rule || ConsiderationTakes(Rule->Answer, std::string_view(path).substr(Rule->Path.size() + 1));
    }

    // The optional members `value` leaves out, by name; settings are always shown, so never absent.
    [[nodiscard]] std::vector<std::string> AbsentMembers(const JsonValue& value, const DataFieldSchema& record,
                                                         const std::string& path) const
    {
        std::vector<std::string> absent;
        for (const DataFieldSchema& member : record.Children)
            if (!member.Required && !SetOnMap(member) && (!value.IsObject() || value.Find(member.Key) == nullptr)
                && !ParametersIn(value, member, path) && SaysSomething(path + "." + member.Key))
                absent.push_back(DataFieldDisplayName(member));
        return absent;
    }

    // `member` as the settings of the asset `record` names, when that asset can be read.
    [[nodiscard]] std::optional<ParameterList> ParametersIn(const JsonValue& record, const DataFieldSchema& member,
                                                            const std::string& path) const
    {
        if (Parameters == nullptr || member.Reference.ParametersOf.empty())
            return std::nullopt;
        ParameterList list{ .Asset = Parameters->AssetNamedBy(record, member), .Field = member, .Path = path };
        list.Given = record.IsObject() ? record.Find(member.Key) : nullptr;
        if (list.Asset.empty())
            return list;
        const DeclaredParameters::Reading* declared = Parameters->Of(list.Asset);
        if (declared == nullptr || !declared->Error.empty())
            return std::nullopt;
        list.Declared = declared->Parameters;
        return list;
    }

    // Why `member` is laid out as a list although the asset `record` names is there.
    [[nodiscard]] std::string UnreadSettings(const JsonValue& record, const DataFieldSchema& member) const
    {
        if (Parameters == nullptr || member.Reference.ParametersOf.empty())
            return {};
        const std::string asset = Parameters->AssetNamedBy(record, member);
        const DeclaredParameters::Reading* declared = Parameters->Of(asset);
        return declared != nullptr && !declared->Error.empty()
            ? std::format("the settings {} declares cannot be read: {}", asset, declared->Error)
            : std::string{};
    }

    void Leaf(PropertyNode& node, const JsonValue& value, const DataFieldSchema& field) const
    {
        const bool number = IsNumberKind(field.Kind);
        if (const std::string* parameter = number ? DataParameterName(value) : nullptr)
        {
            ShowSetByParameter(node, *parameter);
            return;
        }
        node.Value = Text(value, field);
        for (const DataEnumChoice& choice : field.EnumChoices)
            node.Descriptor.Choices.push_back(ChoiceLabel(choice));
        if (Names != nullptr && !field.Reference.NamedIn.empty())
            node.Descriptor.Choices = Names->In(field.Reference.NamedIn);
        if (!node.Descriptor.Choices.empty())
            node.Descriptor.Kind = PropertyKind::Choice;
        // A value no choice names is offered as it is, so showing it changes nothing.
        if (node.Descriptor.Kind == PropertyKind::Choice
            && std::ranges::find(node.Descriptor.Choices, node.Value) == node.Descriptor.Choices.end())
            node.Descriptor.Choices.push_back(node.Value);
        if (field.Kind == DataFieldKind::DataAssetRef && !node.Value.empty())
            node.Descriptor.Verbs.push_back({ .Id = "open", .Label = "Open" });
    }

    static void Describe(PropertyNode& node, const DataFieldSchema& field)
    {
        node.Descriptor.Tooltip = field.Summary;
        node.Descriptor.ReadOnly = field.ReadOnly;
        node.Descriptor.Advanced = field.Advanced;
        node.Descriptor.Multiline = field.Editor.Multiline;
        const SliderRange range = SliderRangeOf(field.Numeric);
        node.Descriptor.Min = range.Min;
        node.Descriptor.Max = range.Max;
        node.Descriptor.Step = field.Numeric.Step.value_or(field.Kind == DataFieldKind::Int ? 1.0 : 0.0);
    }

    void Annotate(PropertyNode& node, const std::string& path) const
    {
        if (Composing == nullptr || path == kDataPathRoot)
            return;
        const CompositionOrigin* origin = Composing->OriginOf(path);
        if (origin == nullptr)
            return;
        LeadTooltip(node, DataOriginText(*origin));
        if (origin->Layer == CompositionLayer::Local && Composing->InheritedAt(path) != nullptr)
        {
            node.Descriptor.Changed = true;
            OfferRevert(node);
        }
        const std::span<const std::string> includes = Composing->Includes();
        if (!includes.empty() && Composing->IsConflicted(path))
            node.Descriptor.Verbs.push_back(
                { .Id = "take", .Label = "Take value from", .Choices = { includes.begin(), includes.end() } });
    }

    static void RemovedRows(std::vector<PropertyNode>& out, const JsonValue& value, const DataFieldSchema& field,
                            const std::string& path, std::string label)
    {
        const std::size_t first = out.size();
        Layout(std::span<const DataValidationError>{}, nullptr, nullptr, nullptr).Field(out, value, field, path, std::move(label));
        for (std::size_t row = first; row < out.size(); ++row)
        {
            Freeze(out[row]);
            out[row].Descriptor.Tooltip = "removed here";
        }
        if (first < out.size())
            out[first].Descriptor.Verbs.push_back({ .Id = "restore", .Label = "Restore" });
    }

    void Elements(PropertyNode& array, const JsonValue& value, const DataFieldSchema& field, const std::string& path) const
    {
        const DataFieldSchema* element = DataFieldElement(field);
        if (element == nullptr)
            return;
        const std::size_t count = value.IsArray() || value.IsObject() ? value.Size() : 0;
        const bool room = DataArrayHasRoom(field, count);
        if (room)
            array.Descriptor.Verbs.push_back({ .Id = "add", .Label = "Add " + ElementName(field) });
        if (const DataFieldSchema* key = Composing != nullptr ? ArrayMergeKey(field) : nullptr)
        {
            KeyedElements(array, value, field, *element, *key, path);
            return;
        }
        for (std::size_t index = 0; value.IsArray() && index < count; ++index)
        {
            const JsonValue& item = value.AsArray()[index];
            const std::size_t first = array.Children.size();
            Field(array.Children, item, *element, std::format("{}[{}]", path, index),
                  ElementLabel(field, item, NumberedLabel(field, index)));
            if (first >= array.Children.size())
                continue;
            array.Children[first].Descriptor.Folded = field.Editor.Widget == "cards";
            std::vector<PropertyVerb>& verbs = array.Children[first].Descriptor.Verbs;
            if (room)
                verbs.push_back({ .Id = "duplicate", .Label = "Duplicate" });
            AppendMoveVerbs(verbs, index, count);
            verbs.push_back({ .Id = "delete", .Label = "Delete", .Removes = true });
        }
    }

    // An inherited element keeps its key. What it changes can be reverted here as well, since a subtype that lays out
    // its members itself has no row to revert them by.
    void KeepInherited(PropertyNode& card, std::string_view key) const
    {
        for (PropertyNode& row : card.Children)
            if (row.Key == std::format("{}.{}", card.Key, key))
                row.Descriptor.ReadOnly = true;
        if (Composing->StatesWithin(card.Key))
            OfferRevert(card);
    }

    void KeyedElements(PropertyNode& array, const JsonValue& value, const DataFieldSchema& field,
                       const DataFieldSchema& element, const DataFieldSchema& key, const std::string& path) const
    {
        const JsonValue* inherited = Composing->InheritedAt(path);
        const bool appendOnly = field.MergePolicy == DataMergePolicy::AppendOnly;
        for (const JsonValue& item : JsonElementsOf(&value))
        {
            const JsonValue* stated = item.IsObject() ? item.Find(key.Key) : nullptr;
            if (stated == nullptr || !stated->IsString())
                continue;
            const std::string name = stated->AsString();
            const std::string elementPath = path + "{" + name + "}";
            const std::size_t first = array.Children.size();
            Field(array.Children, item, element, elementPath, ElementLabel(field, item, name));
            if (first >= array.Children.size())
                continue;
            PropertyNode& card = array.Children[first];
            card.Descriptor.Folded = field.Editor.Widget == "cards";
            const bool isInherited = inherited != nullptr && FindKeyedElement(*inherited, field, name) != nullptr;
            if (appendOnly && isInherited)
            {
                Freeze(card);
                continue;
            }
            card.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
            if (isInherited)
                KeepInherited(card, key.Key);
        }
        if (inherited == nullptr)
            return;
        for (const std::string& name : Composing->RemovedKeysOf(path))
            if (const JsonValue* item = FindKeyedElement(*inherited, field, name))
                RemovedRows(array.Children, *item, element, path + "{" + name + "}", ElementLabel(field, *item, name));
    }

    std::span<const DataValidationError> Errors;
    const DataInheritance* Composing = nullptr;
    const DeclaredParameters* Parameters = nullptr;
    const MeasuredNames* Names = nullptr;
    std::optional<JudgedRule> Rule;
    // The paths of the arguments around here whose question is known.
    std::vector<std::string> DescribedArguments;
};

PropertyEditResult AppliedIf(bool found)
{
    return found ? PropertyEditResult::Applied : PropertyEditResult::Gone;
}

std::optional<std::string_view> RenamedElement(std::string_view path, const DataFieldSchema& root)
{
    const std::optional<std::vector<DataPathStep>> steps = ParseDataPath(path);
    const std::optional<std::string_view> element = DataPathParent(path);
    if (!steps || steps->size() < 2 || !element || (*steps)[steps->size() - 2].Kind != DataPathStepKind::Keyed)
        return std::nullopt;
    const std::optional<std::string_view> list = DataPathParent(*element);
    const DataFieldSchema* field = list ? FieldAt(root, *list) : nullptr;
    const DataFieldSchema* key = field != nullptr ? ArrayMergeKey(UnwrapDataField(*field)) : nullptr;
    if (key == nullptr || key->Key != steps->back().Key)
        return std::nullopt;
    return element;
}

// A fresh element at the end of the list, under a key of its own where the document's patch keys it.
bool AddElement(JsonValue& list, const DataFieldSchema& field)
{
    const DataFieldSchema* element = DataFieldElement(field);
    if (element == nullptr)
        return false;
    JsonValue fresh = CreateDefaultDataValue(*element);
    const DataFieldSchema* key = ArrayMergeKey(field);
    if (key == nullptr || !list.IsObject())
    {
        const std::size_t end = list.IsArray() ? list.AsArray().size() : 0;
        return InsertDataArrayElement(list, field, end, std::move(fresh)) == DataArrayEditResult::Applied;
    }
    JsonValue* stated = fresh.IsObject() ? fresh.Find(key->Key) : nullptr;
    if (stated == nullptr)
        return false;
    if (!stated->IsString() || stated->AsString().empty())
        *stated = JsonValue(MintStableKey());
    const std::string name = stated->AsString();
    list.AsObject().emplace_back(name, std::move(fresh));
    return true;
}

// The optional member shown as `name`, at its default.
bool AddMember(JsonValue& record, const DataFieldSchema& field, std::string_view name)
{
    const auto member = std::ranges::find_if(field.Children, [name](const DataFieldSchema& child) {
        return DataFieldDisplayName(child) == name;
    });
    if (field.Kind != DataFieldKind::Record || member == field.Children.end())
        return false;
    if (!record.IsObject())
        record = JsonValue(JsonValue::Object{});
    if (record.Find(member->Key) == nullptr)
        record.AsObject().emplace_back(member->Key, CreateDefaultDataValue(*member));
    return true;
}

// The list a settings row's key is in, as its path and its field; nothing for any other key.
struct ParameterRowPlace
{
    std::string_view List;
    const DataFieldSchema* Field = nullptr;
    std::string Parameter;
};

std::optional<ParameterRowPlace> ParameterRowAt(std::string_view key, const DataFieldSchema& root)
{
    std::optional<std::vector<DataPathStep>> steps = ParseDataPath(key);
    const std::optional<std::string_view> list = DataPathParent(key);
    const DataFieldSchema* field = list ? FieldAt(root, *list) : nullptr;
    if (field == nullptr || field->Reference.ParametersOf.empty() || steps->back().Kind != DataPathStepKind::Keyed)
        return std::nullopt;
    return ParameterRowPlace{ .List = *list, .Field = field, .Parameter = std::move(steps->back().Key) };
}

// By its key an element is told from a new one, so one that is inherited keeps it.
bool RenamesInherited(const DataDocument& document, const DataFieldSchema& root, std::string_view path)
{
    const std::optional<std::string_view> element =
        ComposedOf(document) != nullptr ? RenamedElement(path, root) : std::nullopt;
    return element.has_value() && FindDataValue(document.InheritedData(), root, *element) != nullptr;
}
} // namespace

std::string DataFieldDisplayName(const DataFieldSchema& field)
{
    return field.DisplayName.empty() ? field.Key : field.DisplayName;
}

std::vector<PropertyNode> DataProperties::Nodes() const
{
    const DataDocument* document = Shown ? Shown() : nullptr;
    const DataSchema* schema = document != nullptr ? Documents.Store().SchemaOf(*document) : nullptr;
    const JsonValue* local = document != nullptr ? document->Data() : nullptr;
    if (schema == nullptr || local == nullptr)
        return {};
    const std::optional<DataInheritance> inheritance = DataInheritance::Of(*document, *schema);
    const JsonValue& data = *document->WholeData();
    std::vector<PropertyNode> nodes;
    const MeasuredNames names = Documents.Store().Measured();
    const Layout layout(document->ValidationErrors(), inheritance ? &*inheritance : nullptr, &Parameters, &names);
    if (const std::string scope = Scope ? Scope() : std::string{}; !scope.empty())
    {
        const DataFieldSchema root = RootAlong(*document, *schema, scope);
        const DataFieldSchema* field = FieldAt(root, scope);
        const JsonValue* value = FindDataValue(data, root, scope);
        const std::optional<std::vector<DataPathStep>> steps = ParseDataPath(scope);
        if (field == nullptr || value == nullptr || !steps || steps->empty())
            return {};
        const std::optional<std::string_view> parent = DataPathParent(scope);
        const DataFieldSchema* list = parent ? FieldAt(root, *parent) : nullptr;
        const DataPathStep& last = steps->back();
        std::string label = Label(UnwrapDataField(*field));
        if (list != nullptr && last.Kind == DataPathStepKind::Index)
            label = ElementLabel(UnwrapDataField(*list), *value, NumberedLabel(UnwrapDataField(*list), last.Index));
        else if (list != nullptr && last.Kind == DataPathStepKind::Keyed)
            label = ElementLabel(UnwrapDataField(*list), *value, last.Key);
        layout.Field(nodes, *value, *field, scope, std::move(label));
    }
    else
    {
        // The root as one group named for the asset's type, so its absent optional
        // members have somewhere to be added from.
        layout.Field(nodes, data, schema->Root, std::string(kDataPathRoot),
                     schema->DisplayName.empty() ? schema->TypeName : schema->DisplayName);
    }
    if (const IDataSubtypeAuthoring* authoring = AuthoringOf(*document))
        authoring->Refine(nodes, *document, *schema);
    return nodes;
}

IDataSubtypeAuthoring* DataProperties::AuthoringOf(const DataDocument& document) const
{
    return Subtypes != nullptr ? Subtypes->Find(document.Subtype()) : nullptr;
}

DataFieldSchema DataProperties::RootAlong(const DataDocument& document, const DataSchema& schema, std::string_view key) const
{
    return WithArgumentFieldsAlong(schema.Root, *document.WholeData(), key, Documents.Store().Measured());
}

PropertyEditResult DataProperties::Rewrite(std::string_view key, const Rewriter& rewrite, DataEdit edit)
{
    DataDocument* document = Shown ? Shown() : nullptr;
    const DataSchema* schema = document != nullptr ? Documents.Store().SchemaOf(*document) : nullptr;
    if (schema == nullptr)
        return PropertyEditResult::Gone;
    JsonValue root = document->CopyRoot();
    JsonValue* data = root.Find("data");
    if (data == nullptr)
        return PropertyEditResult::Gone;
    const PropertyEditResult result = rewrite(*data, *document, RootAlong(*document, *schema, key));
    if (result == PropertyEditResult::Applied)
        Documents.ApplyEdit(*document, std::move(root), edit);
    return result;
}

PropertyEditResult DataProperties::Change(std::string_view key,
                                          const std::function<bool(JsonValue&, const DataFieldSchema&)>& change,
                                          DataEdit edit)
{
    return Rewrite(key, [&](JsonValue& data, const DataDocument& document, const DataFieldSchema& root) {
        const DataPatchLocation at = LocateInPatch(data, ComposedOf(document), root, key, true);
        if (at.Value == nullptr)
            return PropertyEditResult::Gone;
        return change(*at.Value, *at.Field) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    }, edit);
}

std::optional<PropertyEditResult> DataProperties::PreviewParameterEdit(std::string_view key, std::string_view value)
{
    const DataDocument* shown = Shown ? Shown() : nullptr;
    const DataSchema* schema = shown != nullptr ? Documents.Store().SchemaOf(*shown) : nullptr;
    const std::optional<ParameterRowPlace> place = schema != nullptr ? ParameterRowAt(key, schema->Root) : std::nullopt;
    if (!place)
        return std::nullopt;
    return Rewrite(key, [&](JsonValue& data, const DataDocument& document, const DataFieldSchema& root) {
        const std::optional<std::string_view> recordPath = DataPathParent(place->List);
        const JsonValue* record = recordPath ? FindDataValue(*document.WholeData(), root, *recordPath) : nullptr;
        const DeclaredParameters::Reading* declared =
            record != nullptr ? Parameters.Of(Parameters.AssetNamedBy(*record, *place->Field)) : nullptr;
        if (declared == nullptr)
            return PropertyEditResult::Gone;
        const auto parameter = std::ranges::find(declared->Parameters, place->Parameter, &AuthoredParameter::Key);
        const DataPatchLocation list = LocateInPatch(data, ComposedOf(document), root, place->List, true);
        if (parameter == declared->Parameters.end() || list.Value == nullptr)
            return PropertyEditResult::Gone;
        const JsonValue* inherited = FindDataValue(document.InheritedData(), root, key);
        return GiveParameter(*list.Value, *list.Field, *parameter, value, inherited) ? PropertyEditResult::Applied
                                                                                    : PropertyEditResult::Refused;
    }, DataEdit::Preview);
}

PropertyEditResult DataProperties::TakeBackParameterAt(std::string_view key)
{
    return Rewrite(key, [&](JsonValue& data, const DataDocument&, const DataFieldSchema& root) {
        if (!EraseFromPatch(data, root, key))
            return PropertyEditResult::Gone;
        const std::string_view list = *DataPathParent(key);
        if (const JsonValue* left = FindDataValue(data, root, list); left != nullptr && left->IsArray() && left->Size() == 0)
            (void)EraseFromPatch(data, root, list);
        return PropertyEditResult::Applied;
    }, DataEdit::Step);
}

PropertyEditResult DataProperties::Replace(JsonValue whole, DataEdit edit)
{
    DataDocument* document = Shown ? Shown() : nullptr;
    return document != nullptr && Documents.ApplyWhole(*document, std::move(whole), edit) ? PropertyEditResult::Applied
                                                                                         : PropertyEditResult::Gone;
}

bool DataProperties::BeginEdit(std::string_view key)
{
    DataDocument* document = Shown ? Shown() : nullptr;
    const DataSchema* schema = document != nullptr ? Documents.Store().SchemaOf(*document) : nullptr;
    if (schema == nullptr || document->Data() == nullptr)
        return false;
    const std::string_view path = key.ends_with(kSwitch) ? key.substr(0, key.size() - 1) : key;
    // A key the schema does not lay out may be one the subtype writes itself.
    const DataFieldSchema root = RootAlong(*document, *schema, path);
    const DataFieldSchema* field = FieldAt(root, path);
    if (field != nullptr ? field->ReadOnly : AuthoringOf(*document) == nullptr)
        return false;
    document->BeginEdit();
    return true;
}

std::optional<PropertyEditResult> DataProperties::PreviewSubtypeEdit(std::string_view key, std::string_view value)
{
    const DataDocument* document = Shown ? Shown() : nullptr;
    const IDataSubtypeAuthoring* authoring = document != nullptr ? AuthoringOf(*document) : nullptr;
    const DataSchema* schema = authoring != nullptr ? Documents.Store().SchemaOf(*document) : nullptr;
    if (schema == nullptr || document->Data() == nullptr)
        return std::nullopt;
    if (RenamesInherited(*document, schema->Root, key))
        return PropertyEditResult::Refused;
    JsonValue data = *document->WholeData();
    const DataSubtypeEdit written = authoring->Write(key, value, data, *schema);
    if (written == DataSubtypeEdit::Applied)
        return Replace(std::move(data), DataEdit::Preview);
    return written != DataSubtypeEdit::NotMine ? std::optional(PropertyEditResultOf(written)) : std::nullopt;
}

PropertyEditResult DataProperties::PreviewEdit(std::string_view key, std::string_view value)
{
    // The row would lose its own element before the edit ends.
    return KeyedElementRenamedBy(key) ? PropertyEditResult::Unchanged : Write(key, value);
}

std::optional<std::string_view> DataProperties::KeyedElementRenamedBy(std::string_view key) const
{
    const DataDocument* document = Shown ? Shown() : nullptr;
    const DataSchema* schema = document != nullptr ? Documents.Store().SchemaOf(*document) : nullptr;
    return schema != nullptr && ComposedOf(*document) != nullptr ? RenamedElement(key, schema->Root) : std::nullopt;
}

PropertyEditResult DataProperties::Write(std::string_view key, std::string_view value)
{
    if (const std::optional<PropertyEditResult> taken = PreviewSubtypeEdit(key, value))
        return *taken;
    if (const std::optional<PropertyEditResult> given = PreviewParameterEdit(key, value))
        return *given;
    if (key.ends_with(kSwitch))
        return Change(key.substr(0, key.size() - 1), [value](JsonValue& held, const DataFieldSchema& field) {
            const std::optional<bool> on = ParseToggle(value);
            const DataFieldSchema* child = DataFieldElement(field);
            if (!on.has_value() || child == nullptr)
                return false;
            held = *on ? CreateDefaultDataValue(*child) : JsonValue();
            return true;
        }, DataEdit::Preview);
    if (const std::optional<std::string_view> element = KeyedElementRenamedBy(key))
        return Rewrite(key, [&](JsonValue& data, const DataDocument& shown, const DataFieldSchema& root) {
            return RenameKeyedElement(data, shown.InheritedData(), root, *element, value) ? PropertyEditResult::Applied
                                                                                          : PropertyEditResult::Refused;
        }, DataEdit::Preview);
    return Change(key, [this, value](JsonValue& held, const DataFieldSchema& field) {
        std::optional<JsonValue> parsed = Parse(value, UnwrapDataField(field));
        if (!parsed.has_value())
            return false;
        const DataFieldKind kind = UnwrapDataField(field).Kind;
        // A reference chosen by its path is written with its asset's id.
        if ((kind == DataFieldKind::AssetRef || kind == DataFieldKind::DataAssetRef) && !value.empty())
            parsed = AssetRefToJson(Documents.Store().Current(AssetRef{ .Path = std::string(value) }));
        held = std::move(*parsed);
        return true;
    }, DataEdit::Preview);
}

PropertyEditResult DataProperties::CommitEdit(std::string_view key, std::string_view value)
{
    const PropertyEditResult previewed = Write(key, value);
    DataDocument* document = Shown ? Shown() : nullptr;
    if (document == nullptr || !document->IsEditing())
        return previewed;
    if (previewed == PropertyEditResult::Refused || previewed == PropertyEditResult::Gone)
    {
        CancelEdit(key);
        return previewed;
    }
    Documents.Store().CommitEdit(*document);
    return previewed;
}

void DataProperties::CancelEdit(std::string_view)
{
    if (DataDocument* document = Shown ? Shown() : nullptr)
        Documents.Store().CancelEdit(*document);
}

std::vector<std::string> DataProperties::Candidates(std::string_view key) const
{
    const DataDocument* document = Shown ? Shown() : nullptr;
    const DataSchema* schema = document != nullptr ? Documents.Store().SchemaOf(*document) : nullptr;
    const JsonValue* data = document != nullptr ? document->WholeData() : nullptr;
    if (schema == nullptr || data == nullptr)
        return {};
    if (const IDataSubtypeAuthoring* authoring = AuthoringOf(*document))
        if (std::optional<std::vector<std::string>> own = authoring->Candidates(key, *data))
            return *own;
    const DataFieldSchema root = RootAlong(*document, *schema, key);
    const DataFieldSchema* field = FieldAt(root, key);
    if (field == nullptr || UnwrapDataField(*field).Kind != DataFieldKind::DataAssetRef)
        return {};
    return Documents.Store().DataAssetPaths(UnwrapDataField(*field).Reference.DataSubtype);
}

std::optional<PropertyEditResult> DataProperties::ActAsSubtype(std::string_view key, std::string_view verb,
                                                               std::string_view choice)
{
    const DataDocument* document = Shown ? Shown() : nullptr;
    IDataSubtypeAuthoring* authoring = document != nullptr ? AuthoringOf(*document) : nullptr;
    if (authoring == nullptr)
        return std::nullopt;
    if (const DataSubtypeEdit taken = authoring->Act(key, verb, *document); taken != DataSubtypeEdit::NotMine)
        return PropertyEditResultOf(taken);
    JsonValue changed = document->Data() != nullptr ? *document->WholeData() : JsonValue();
    const DataSubtypeEdit performed = authoring->Perform(key, verb, choice, changed);
    if (performed == DataSubtypeEdit::Applied)
        return Replace(std::move(changed), DataEdit::Step);
    return performed != DataSubtypeEdit::NotMine ? std::optional(PropertyEditResultOf(performed)) : std::nullopt;
}

PropertyEditResult DataProperties::Act(std::string_view key, std::string_view verb, std::string_view choice)
{
    if (const std::optional<PropertyEditResult> taken = ActAsSubtype(key, verb, choice))
        return *taken;
    const DataDocument* document = Shown ? Shown() : nullptr;
    const DataSchema* schema = document != nullptr ? Documents.Store().SchemaOf(*document) : nullptr;
    if (schema == nullptr || document->Data() == nullptr)
        return PropertyEditResult::Gone;
    if (verb == "open")
    {
        const JsonValue* held = FindDataValue(*document->WholeData(), schema->Root, key);
        const std::optional<AssetRef> ref = held != nullptr ? AssetRefFromJson(*held) : std::nullopt;
        if (!ref || ref->Path.empty())
            return PropertyEditResult::Gone;
        std::string error;
        return Documents.OpenOrFocus(ref->Path, error) != nullptr ? PropertyEditResult::Applied
                                                                  : PropertyEditResult::Refused;
    }
    const bool inherited = FindDataValue(document->InheritedData(), schema->Root, key) != nullptr;
    if ((verb == "revert" || (verb == "remove" && !inherited)) && ParameterRowAt(key, schema->Root))
        return TakeBackParameterAt(key);
    if (verb == "revert" || verb == "restore")
        return Rewrite(key, [&](JsonValue& data, const DataDocument&, const DataFieldSchema& root) {
            return AppliedIf(EraseFromPatch(data, root, key));
        }, DataEdit::Step);
    if (verb == "take")
    {
        const std::optional<JsonValue> fragment = Documents.Store().ComposedData(choice);
        const JsonValue* taken = fragment ? FindDataValue(*fragment, schema->Root, key) : nullptr;
        if (taken == nullptr)
            return PropertyEditResult::Refused;
        return Change(key, [value = *taken](JsonValue& held, const DataFieldSchema&) {
            held = value;
            return true;
        }, DataEdit::Step);
    }
    if (verb == "remove" && ComposedOf(*document) != nullptr)
        return Rewrite(key, [&](JsonValue& data, const DataDocument& shown, const DataFieldSchema& root) {
            return AppliedIf(RemoveFromPatch(data, ComposedOf(shown), shown.InheritedData(), root, key));
        }, DataEdit::Step);
    if (verb == "add")
        return Change(key, [choice](JsonValue& held, const DataFieldSchema& described) {
            const DataFieldSchema& field = UnwrapDataField(described);
            return field.Kind == DataFieldKind::Array ? AddElement(held, field) : AddMember(held, field, choice);
        }, DataEdit::Step);

    const std::optional<std::string_view> parent = DataPathParent(key);
    const std::optional<std::vector<DataPathStep>> steps = ParseDataPath(key);
    if (!parent.has_value() || !steps.has_value())
        return PropertyEditResult::Gone;
    const DataPathStep step = steps->back();
    return Change(*parent, [&](JsonValue& held, const DataFieldSchema& described) {
        if (verb == "remove" && step.Kind == DataPathStepKind::Member && held.IsObject())
        {
            std::erase_if(held.AsObject(), [&](const auto& member) { return member.first == step.Key; });
            return true;
        }
        if (step.Kind != DataPathStepKind::Index)
            return false;
        if (verb == "duplicate")
            return DuplicateDataArrayElement(held, UnwrapDataField(described), step.Index) == DataArrayEditResult::Applied;
        if (verb == "delete")
            return DeleteDataArrayElement(held, step.Index) == DataArrayEditResult::Applied;
        if (const int places = MoveVerbPlaces(verb); places != 0)
            return MoveDataArrayElement(held, step.Index, places) == DataArrayEditResult::Applied;
        return false;
    }, DataEdit::Step);
}
