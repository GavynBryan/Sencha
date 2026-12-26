#pragma once

#include "logic/LogicGraphEdits.h"
#include "logic/LogicGraphKeys.h"
#include "logic/LogicGraphOutline.h"
#include "properties/PropertyNode.h"

#include <core/json/JsonValue.h>

#include <span>
#include <string>
#include <string_view>

struct DataAssetTypeRegistration;

// What each element of a graph's lists shows beside what the graph's schema already lays out, and the edits to it.

struct LogicGraphSheet
{
    const LogicGraphOutline& Outline;
    // The kinds of data asset there are.
    std::span<const DataAssetTypeRegistration> DataTypes;
};

// What the element does, as a person would say it.
[[nodiscard]] std::string LogicGraphElementTitle(const JsonValue& data, const LogicGraphElement& element,
                                                 const LogicGraphOutline& outline);
// Titles `card`, the element's own, and adds its rows.
void AppendLogicGraphElementRows(const JsonValue& data, const LogicGraphElement& element,
                                 const LogicGraphSheet& sheet, PropertyNode& card);
// Whether `key` is one of those rows, or a key that others name it by.
[[nodiscard]] bool IsLogicGraphElementRow(const LogicGraphKey& key);
// False when refused, whatever `data` then holds.
[[nodiscard]] bool SetLogicGraphElementRow(JsonValue& data, const LogicGraphKey& key, const LogicGraphSheet& sheet,
                                           std::string_view value);
[[nodiscard]] bool ActOnLogicGraphElementRow(JsonValue& data, const LogicGraphKey& key,
                                             const LogicGraphSheet& sheet, std::string_view verb,
                                             std::string_view choice);
