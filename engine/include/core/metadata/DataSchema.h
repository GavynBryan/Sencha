#pragma once

#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

enum class DataFieldKind : uint8_t
{
    Bool,
    Int,
    Float,
    String,
    Enum,
    Vector,
    Record,
    Array,
    Optional,
    AssetRef,
    DataAssetRef,
    GameplayTag,
    // An entity the content names by its persistent identity, spelled as the
    // sixteen lowercase hex digits PersistentEntityIdToString produces. A
    // JSON number cannot hold sixty-four bits, and a runtime entity index is
    // not an identity anything may author, so the text form is the only one
    // this kind accepts. Resolving it to a live generational handle needs a
    // World and therefore belongs to whoever binds the data, not here.
    //
    // Appended, like every kind before it: the value is not persisted, but
    // renumbering would still silently repoint every schema built against an
    // older header in a module that was not rebuilt.
    Entity,
    // The stable identity of an element within its asset: what selection, undo
    // and references hold on to, so reordering never repoints them. Up to 64 of
    // [A-Za-z0-9_-]; editors mint 16 hex digits. Unique among an array's
    // elements; wider uniqueness is the subtype compiler's to check.
    StableKey,
};

// Whether `text` can be a StableKey value.
[[nodiscard]] bool IsValidStableKey(std::string_view text);

// The kind as an author reads it: "int", "choice", "data asset".
[[nodiscard]] std::string_view DataFieldKindName(DataFieldKind kind);

using DataDefaultValue = std::variant<std::monostate, bool, int64_t, double, std::string>;

struct DataNumericConstraints
{
    std::optional<double> Minimum;
    std::optional<double> Maximum;
    std::optional<double> Step;
};

struct DataEnumChoice
{
    std::string Value;
    std::string DisplayName;
    std::string Description;
};

// What a String field names, for a name out of a catalog the host holds.
enum class DataNamedIn : std::uint8_t
{
    Nothing,
    // An authored query that answers a number or a yes or no.
    MeasuringQueries,
    CandidateMeasures,
};

struct DataReferenceConstraints
{
    AssetType AssetTypeFilter = AssetType::Unknown;
    std::string DataSubtype;

    // Entity fields only. Authoring metadata, not part of the contract.
    std::string ComponentIdentity;

    // Optional entity fields only. What the value says still holds without the entity, so it is left out for a machine
    // that is never told of it.
    bool OmitUnreplicated = false;

    // StableKey fields only. The key was declared elsewhere and this names it,
    // so a copy of the record keeps it.
    bool KeyDeclaredElsewhere = false;

    // Arrays of AuthoredParameterValue only. Where the record holding the list names the
    // data asset that declares them: "tactic", "ability.data". Authoring metadata, not part
    // of the contract.
    std::string ParametersOf;

    // String fields only. An editor offers the names there are. Authoring metadata, not part
    // of the contract: content may be written before what it names is.
    DataNamedIn NamedIn = DataNamedIn::Nothing;
};

// How an authoring surface should present a field, when the default layout
// reads badly for the data. Presentation only: a hint never changes what is
// authored or how it validates, and a surface that ignores hints is still
// correct.
//
// Recognized Widget values:
//   "cards"   on an Array  -- one collapsed row per element, titled by TitleKey,
//                             for arrays whose elements are records worth
//                             reading as a list rather than expanding at once.
//   "compact" on a Record  -- absent optional members are offered through one
//                             popup instead of a button each, for records with
//                             many optional members.
//   "direction" on a Vector -- a way to point rather than an amount; a surface
//                             starting one offers forward, +Z, not zero.
//   "color"   on a Vector  -- three channels, linear red, green and blue, picked
//                             as a colour rather than typed as numbers.
struct DataEditorHint
{
    std::string Widget;

    // Array element key whose value titles the row. Names the element by what
    // the author called it rather than by its index. Falls back to the element's
    // display name and position when absent or empty.
    std::string TitleKey;

    bool Multiline = false;
};

enum class DataMergePolicy : uint8_t
{
    Override,
    AppendOnly,
};

struct DataFieldSchema
{
    std::string Key;
    std::string DisplayName;
    std::string Summary;
    std::string Description;
    std::string Units;

    DataFieldKind Kind = DataFieldKind::String;
    DataDefaultValue Default;
    DataNumericConstraints Numeric;
    DataReferenceConstraints Reference;
    DataEditorHint Editor;

    // Record: one child per named member.
    // Array/Optional: exactly one child describing the element/value.
    std::vector<DataFieldSchema> Children;
    std::vector<DataEnumChoice> EnumChoices;
    uint32_t VectorLength = 3;
    // Vector of three: a place somebody holds, in the space they stand in. What takes it finds by itself which side
    // of a link's opening the place is on (docs/zone/links.md, "Which side a shot starts on").
    bool HeldPoint = false;

    std::string MergeKey;
    DataMergePolicy MergePolicy = DataMergePolicy::Override;
    // Record: it may hold members no child describes, for its reader to check.
    bool OpenMembers = false;
    // Array: the most elements it may hold.
    std::optional<uint32_t> MaxElements;

    bool Required = true;
    bool Advanced = false;
    bool ReadOnly = false;
    bool Deprecated = false;
};

struct DataSchema
{
    std::string TypeName;
    std::string DisplayName;
    std::string Description;
    DataFieldSchema Root;
    bool AllowUnknownFields = false;
    // A number may be { "param": "<key>" }, filled in before the value is compiled.
    bool NumbersNameParameters = false;
};

// Whether `path` is `ancestor` or a value inside it.
[[nodiscard]] bool DataPathIsUnder(std::string_view path, std::string_view ancestor);

struct DataValidationError
{
    std::string Path;
    std::string Message;
};

// A field with its identity and kind set. Callers adjust constraints,
// defaults and children on the returned value.
[[nodiscard]] DataFieldSchema MakeOptionalDataField(DataFieldKind kind, std::string key, std::string displayName,
                                                    std::string summary = {});
[[nodiscard]] DataFieldSchema MakeDataField(DataFieldKind kind, std::string key,
                                            std::string displayName, std::string summary = {});

// The named member of a record schema, or null. Record members are a short
// ordered list, so this is a linear scan by design.
[[nodiscard]] const DataFieldSchema* FindChild(const DataFieldSchema& parent,
                                               std::string_view key);

// The key `value` names when it is { "param": "<key>" }, otherwise null.
[[nodiscard]] const std::string* DataParameterName(const JsonValue& value);

struct DataValueRules
{
    bool AllowUnknownFields = false;
    bool NumbersNameParameters = false;
    bool RequireMembers = true;
    // An absent member takes its declared default before it is checked.
    bool FillDefaults = false;
    // Asset, data asset, tag and entity fields: empty to accept, otherwise why
    // not. Unset accepts their text forms (an asset path or {id, path}, a tag
    // name, sixteen hex digits) as data assets author them.
    std::function<std::string(const JsonValue& value, const DataFieldSchema& field)> CheckReference;
};

// Checks `value` against `field`, where null means the member was left out.
// When `out` is given it receives the value as checked, with defaults filled
// under FillDefaults; a member left out with no default to fill stays out, so
// `out` satisfies the schema it was checked against.
[[nodiscard]] bool NormalizeDataValue(const JsonValue* value,
                                      const DataFieldSchema& field,
                                      std::string_view path,
                                      const DataValueRules& rules,
                                      JsonValue* out,
                                      std::vector<DataValidationError>& errors);

// What an optional wraps, or the field itself.
[[nodiscard]] const DataFieldSchema* UnwrapDataField(const DataFieldSchema* field);
[[nodiscard]] const DataFieldSchema& UnwrapDataField(const DataFieldSchema& field);

[[nodiscard]] bool IsVector3Field(const DataFieldSchema& field);
[[nodiscard]] bool IsNumberKind(DataFieldKind kind);

[[nodiscard]] const DataFieldSchema* DataFieldElement(const DataFieldSchema& field);

[[nodiscard]] DataFieldSchema MakeKeyedListRecordSchema(std::string listKey, std::string elementKey);

[[nodiscard]] const DataFieldSchema* ArrayMergeKey(const DataFieldSchema& array);

enum class DataValidationMode : uint8_t
{
    Complete,
    Partial,
};

[[nodiscard]] bool ValidateDataAgainstSchema(const JsonValue& value,
                                             const DataSchema& schema,
                                             std::vector<DataValidationError>& errors,
                                             DataValidationMode mode = DataValidationMode::Complete);

// One line naming the first few errors, for load and compile messages.
[[nodiscard]] std::string FormatDataValidationErrors(std::span<const DataValidationError> errors);

class DataSchemaRegistry
{
public:
    [[nodiscard]] bool Register(DataSchema schema);
    [[nodiscard]] bool Unregister(std::string_view typeName);

    [[nodiscard]] const DataSchema* Find(std::string_view typeName) const;
    [[nodiscard]] std::span<const DataSchema> Entries() const;

private:
    std::vector<DataSchema> Schemas;
};
