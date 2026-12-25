#pragma once

#include "properties/PropertyNode.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>

// What a condition is about, as properties: anything it can read where it stands, never a constant.

struct AuthoredSubject
{
    // Null when none is written.
    const JsonValue* Reading = nullptr;
    // What it may be instead.
    std::span<const ReadableValue> Offered;
    const AuthoringNames& Names;
};

// The one it is, keyed `key`, and what a query is asked with, keyed "<key>.arguments.<name>".
void AppendSubjectRows(const std::string& key, std::string label, const AuthoredSubject& subject, PropertyNode& into);
// The reading with `part` of it set: all of it when that is empty, or "arguments.<name>.<part>". None when refused.
[[nodiscard]] std::optional<JsonValue> EditedSubject(const AuthoredSubject& subject, std::string_view part,
                                                     std::string_view value);
