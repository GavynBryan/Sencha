#pragma once

#include <authored/AuthoredQueryRegistry.h>
#include <authored/AuthoredValueCompiler.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

// What an authored value can read where it stands, besides a constant or a placed entity.

// One thing it can read: how it is listed, how it is written, and what kind of value it gives. A record's
// members are listed after the whole of it, as "<name>: <member>".
struct ReadableValue
{
    std::string Name;
    JsonValue Written;
    DataFieldSchema Field;
};

// Where such things come from.
struct ReadableSourceKind
{
    // The member a value read from it is written with.
    std::string_view Member;
    std::string_view Label;
    std::string_view Summary;
    // Put before its names where several sources are listed together; empty for one whose names say enough.
    std::string_view Prefix;
};

struct ReadableSource
{
    const ReadableSourceKind* Kind = nullptr;
    std::vector<ReadableValue> Values;
    // Any number it gives does for a number, whole or not.
    bool AnyNumber = false;
    // Whether `field` may not be given what is written so, though it takes that kind of value. Null refuses none.
    bool (*FieldRefuses)(const JsonValue& written, const DataFieldSchema& field) = nullptr;
};

// The kind whose values are written with `member`, or null.
[[nodiscard]] const ReadableSourceKind* FindReadableSourceKind(std::string_view member);
// The kind `value` is read from, or null for a constant, a placed entity or nothing.
[[nodiscard]] const ReadableSourceKind* ReadableSourceKindOf(const JsonValue* value);

// The names an engine compiler resolves, by the kind of name each is, in its order.
[[nodiscard]] std::vector<ReadableSource> ReadableNames(std::span<const AuthoredName> names);
// The settings a definition's `data` declares, each giving a number, a text or a tag.
[[nodiscard]] ReadableSource ReadableParameters(const JsonValue& data);
// Every query, written without what it is asked with.
[[nodiscard]] ReadableSource ReadableQueries(const AuthoredQueryRegistry& queries);

// Where only something read can stand, a port is written by its name alone. Each turns one form into the other.
[[nodiscard]] JsonValue PortByName(const JsonValue& reading);
[[nodiscard]] JsonValue ReadingByName(const JsonValue& written);

// Those of `sources` in one list, each named so that no two read alike.
[[nodiscard]] std::vector<ReadableValue> EveryReadable(std::span<const ReadableSource> sources);

// The one `value` reads, or null.
[[nodiscard]] const ReadableValue* FindReadable(std::span<const ReadableValue> readable, const JsonValue& value);
// The same, of one kind of value.
[[nodiscard]] std::vector<ReadableValue> ReadableOfKind(std::span<const ReadableSource> sources, DataFieldKind kind);

// How `value` is listed, whether or not it still can be read.
[[nodiscard]] std::string ReadableName(std::span<const ReadableValue> readable, const JsonValue& value);
[[nodiscard]] std::vector<std::string_view> ReadableNamesOf(std::span<const ReadableValue> readable);
