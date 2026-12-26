#pragma once

#include "properties/PropertyNode.h"

#include <authored/AuthoredParameters.h>
#include <core/json/JsonValue.h>

#include <span>
#include <string>
#include <string_view>

class DataInheritance;
struct DataFieldSchema;

// A list of AuthoredParameterValue shown as the settings its record may change: one row for
// each parameter the asset the record names declares, whether or not the record gives it.
// Docs: editor/ARCHITECTURE.md, Data workspace.
struct ParameterList
{
    std::span<const AuthoredParameter> Declared = {};
    // The asset that declares them.
    std::string Asset;
    // The list as the document has it, with what it inherits; null when it gives none.
    const JsonValue* Given = nullptr;
    const DataFieldSchema& Field;
    std::string Path;
};

// The asset whose parameters `list` gives, by the reference `record` holds; empty when it names none.
[[nodiscard]] std::string DeclaringAsset(const JsonValue& record, const DataFieldSchema& list);

// Every declared parameter as a row keyed `<list path>{<key>}`, then what the list gives and
// the asset does not declare. `inheritance` is null for a document that composes from no other.
[[nodiscard]] PropertyNode ParameterRows(const ParameterList& list, const DataInheritance* inheritance);

// A value written as { "param": "<key>" }, shown by the parameter's name and not edited in place.
void ShowSetByParameter(PropertyNode& row, std::string_view parameter);

// Gives `parameter` what `text` reads as, in the document's own `list`. An `inherited` element
// takes the value alone. False when the parameter does not accept it.
[[nodiscard]] bool GiveParameter(JsonValue& list, const DataFieldSchema& field, const AuthoredParameter& parameter,
                                 std::string_view text, bool inherited);
