#pragma once

#include <authored/AuthoredValueTraits.h>
#include <core/assets/AssetRef.h>
#include <core/assets/AssetRefCodec.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchemaFields.h>

#include <cmath>
#include <concepts>
#include <cstddef>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Reads authored JSON into the C++ members a record or data type declares, once
// the JSON has passed the schema AuthoredValueTraits<T>::Describe gives it. Usage
// and the member types it reads: docs/gameplay/authored-api.md, "Data types".

struct AuthoredDataReading
{
    // Every asset a reference member named, in the order read.
    std::vector<AssetRef> Dependencies;
    // Where the value being read sits, for the error.
    std::string Path = "$";
    std::string Error;

    bool Fail(std::string_view message)
    {
        if (Error.empty())
            Error = std::format("{}: {}", Path, message);
        return false;
    }
};

// A record, or a data type, whose generated traits read it from JSON.
template<typename T>
concept AuthoredDataRecord = requires(const JsonValue& value, T& out, AuthoredDataReading& reading) {
    { AuthoredValueTraits<T>::ReadData(value, out, reading) } -> std::same_as<bool>;
};

// A value checked or derived once its members are read: `static std::string Finish(T&)`,
// empty when it is fine.
template<typename T>
concept AuthoredDataFinished = requires(T& value) {
    { T::Finish(value) } -> std::convertible_to<std::string>;
};

template<typename T>
inline constexpr bool IsStdVector = false;
template<typename T>
inline constexpr bool IsStdVector<std::vector<T>> = true;

template<typename T>
inline constexpr bool IsAuthoredVec = false;
template<int N, typename T>
inline constexpr bool IsAuthoredVec<Vec<N, T>> = (std::same_as<T, float> || std::same_as<T, double>);

// What a record or data type may hold, checked by generated static_asserts.
template<typename T>
consteval bool IsAuthoredDataValue()
{
    if constexpr (IsStdOptional<T> || IsStdVector<T>)
        return IsAuthoredDataValue<typename T::value_type>();
    else
        return std::same_as<T, std::string> || std::same_as<T, bool> || AuthoredInteger<T>
            || std::same_as<T, float> || std::same_as<T, double> || (std::is_enum_v<T> && HasEnumSchema<T>)
            || IsAuthoredVec<T> || AuthoredDataRecord<T>;
}

// Whether a reference annotation fits: the member is text, or a list or optional of it.
template<typename T>
consteval bool IsAuthoredDataText()
{
    if constexpr (IsStdOptional<T> || IsStdVector<T>)
        return IsAuthoredDataText<typename T::value_type>();
    else
        return std::same_as<T, std::string>;
}

template<typename T>
bool ReadAuthoredData(const JsonValue& value, T& out, AuthoredDataReading& reading,
                      AssetType reference = AssetType::Unknown);

// A string that names an asset, in either text form; the asset becomes a
// dependency. An empty string names none.
inline bool ReadAuthoredReference(const JsonValue& value, std::string& out, AuthoredDataReading& reading,
                                  AssetType reference)
{
    if (value.IsString() && value.AsString().empty())
    {
        out.clear();
        return true;
    }
    const std::optional<AssetRef> named = AssetRefFromJson(value);
    if (!named.has_value())
        return reading.Fail("expected an asset path");
    out = named->Path;
    if (!out.empty())
        reading.Dependencies.push_back(AssetRef{ .Type = reference, .Path = out });
    return true;
}

template<typename T>
bool ReadAuthoredNumber(const JsonValue& value, T& out, AuthoredDataReading& reading)
{
    if (!value.IsNumber() || !std::isfinite(value.AsNumber()))
        return reading.Fail("expected a finite number");
    const double number = value.AsNumber();
    if constexpr (std::floating_point<T>)
    {
        if (std::fabs(number) > static_cast<double>(std::numeric_limits<T>::max()))
            return reading.Fail("number out of range");
    }
    else
    {
        if (std::floor(number) != number || number < static_cast<double>(std::numeric_limits<T>::min())
            || number > static_cast<double>(std::numeric_limits<T>::max()))
            return reading.Fail("expected a whole number in range");
    }
    out = static_cast<T>(number);
    return true;
}

template<typename E>
bool ReadAuthoredEnum(const JsonValue& value, E& out, AuthoredDataReading& reading)
{
    if (value.IsString())
        for (const auto& declared : EnumSchema<E>::Values)
            if (declared.Name == value.AsString())
            {
                out = declared.Value;
                return true;
            }
    return reading.Fail("expected one of the enum's names");
}

template<int N, typename T>
bool ReadAuthoredVector(const JsonValue& value, Vec<N, T>& out, AuthoredDataReading& reading)
{
    if (!value.IsArray() || value.AsArray().size() != static_cast<std::size_t>(N))
        return reading.Fail(std::format("expected {} numbers", N));
    for (int index = 0; index < N; ++index)
        if (!ReadAuthoredNumber(value.AsArray()[static_cast<std::size_t>(index)], out[index], reading))
            return false;
    return true;
}

template<typename T>
bool ReadAuthoredElements(const JsonValue& value, std::vector<T>& out, AuthoredDataReading& reading,
                          AssetType reference)
{
    if (!value.IsArray())
        return reading.Fail("expected an array");
    out.assign(value.AsArray().size(), T{});
    const std::string path = reading.Path;
    for (std::size_t index = 0; index < out.size(); ++index)
    {
        reading.Path = std::format("{}[{}]", path, index);
        if (!ReadAuthoredData(value.AsArray()[index], out[index], reading, reference))
            return false;
    }
    reading.Path = path;
    return true;
}

template<typename T>
bool FinishAuthoredData(T& value, AuthoredDataReading& reading)
{
    if constexpr (AuthoredDataFinished<T>)
    {
        const std::string problem = T::Finish(value);
        if (!problem.empty())
            return reading.Fail(problem);
    }
    return true;
}

template<typename T>
bool ReadAuthoredOptional(const JsonValue& value, std::optional<T>& out, AuthoredDataReading& reading,
                          AssetType reference)
{
    if (value.IsNull())
    {
        out.reset();
        return true;
    }
    out.emplace();
    return ReadAuthoredData(value, *out, reading, reference);
}

inline bool ReadAuthoredText(const JsonValue& value, std::string& out, AuthoredDataReading& reading,
                             AssetType reference)
{
    if (reference != AssetType::Unknown)
        return ReadAuthoredReference(value, out, reading, reference);
    if (!value.IsString())
        return reading.Fail("expected a string");
    out = value.AsString();
    return true;
}

inline bool ReadAuthoredBool(const JsonValue& value, bool& out, AuthoredDataReading& reading)
{
    if (!value.IsBool())
        return reading.Fail("expected true or false");
    out = value.AsBool();
    return true;
}

template<typename T>
bool ReadAuthoredData(const JsonValue& value, T& out, AuthoredDataReading& reading, AssetType reference)
{
    if constexpr (IsStdOptional<T>)
        return ReadAuthoredOptional(value, out, reading, reference);
    else if constexpr (IsStdVector<T>)
        return ReadAuthoredElements(value, out, reading, reference);
    else if constexpr (std::same_as<T, std::string>)
        return ReadAuthoredText(value, out, reading, reference);
    else if constexpr (std::same_as<T, bool>)
        return ReadAuthoredBool(value, out, reading);
    else if constexpr (AuthoredInteger<T> || std::same_as<T, float> || std::same_as<T, double>)
        return ReadAuthoredNumber(value, out, reading);
    else if constexpr (std::is_enum_v<T> && HasEnumSchema<T>)
        return ReadAuthoredEnum(value, out, reading);
    else if constexpr (IsAuthoredVec<T>)
        return ReadAuthoredVector(value, out, reading);
    else if constexpr (AuthoredDataRecord<T>)
    {
        if (!value.IsObject())
            return reading.Fail("expected an object");
        return AuthoredValueTraits<T>::ReadData(value, out, reading);
    }
    else
        static_assert(sizeof(T) == 0, "not a type an authored record or data type can hold");
}

// A member left out keeps the value it already has: its default, or what the
// schema's validation allowed to be absent.
template<typename T>
bool ReadAuthoredDataMember(const JsonValue& record, std::string_view key, T& out, AuthoredDataReading& reading,
                            AssetType reference = AssetType::Unknown)
{
    const JsonValue* value = record.Find(key);
    if (value == nullptr)
        return true;
    const std::string path = reading.Path;
    reading.Path = std::format("{}.{}", path, key);
    const bool read = ReadAuthoredData(*value, out, reading, reference);
    reading.Path = path;
    return read;
}

// Empty when `value` satisfies `field`, otherwise its problems with their paths below `at`.
[[nodiscard]] std::string CheckAuthoredData(const JsonValue& value, const DataFieldSchema& field, std::string_view at);

// Checks `value` against what T's traits describe, then reads it. False with
// `error` naming the member when either fails or T's Finish refuses it. `at` is
// where `value` sits in its document.
template<typename T>
[[nodiscard]] bool CheckAndReadAuthoredData(const JsonValue& value, T& out, std::string& error, std::string_view at,
                                            std::vector<AssetRef>* dependencies = nullptr)
{
    DataFieldSchema field;
    AuthoredValueTraits<T>::Describe(field);
    error = CheckAuthoredData(value, field, at);
    if (!error.empty())
        return false;
    out = T{};
    AuthoredDataReading reading;
    reading.Path = std::string(at);
    if (!ReadAuthoredData(value, out, reading))
    {
        error = std::move(reading.Error);
        return false;
    }
    if (dependencies != nullptr)
        *dependencies = std::move(reading.Dependencies);
    return true;
}

// An optional list of a record type, shown as one row for each, titled by its key.
template<typename Record>
[[nodiscard]] DataFieldSchema AuthoredRecordCards(std::string key, std::string label)
{
    DataFieldSchema element;
    AuthoredValueTraits<Record>::Describe(element);
    return DataField::Cards(std::move(key), std::move(label), std::move(element));
}

// The innermost field of an optional or a list: where a member's bounds and
// reference kind apply.
[[nodiscard]] inline DataFieldSchema& AuthoredLeafField(DataFieldSchema& field)
{
    DataFieldSchema* leaf = &field;
    while ((leaf->Kind == DataFieldKind::Optional || leaf->Kind == DataFieldKind::Array) && leaf->Children.size() == 1)
        leaf = &leaf->Children.front();
    return *leaf;
}

// A member's default in its schema, for the kinds a schema default can spell.
template<typename T>
void DescribeAuthoredDefault(DataFieldSchema& field, const T& value)
{
    if constexpr (CanRepresentSchemaDefault<T>)
        field.Default = AuthoredSchemaDefault<T>::ToDefault(value);
}
