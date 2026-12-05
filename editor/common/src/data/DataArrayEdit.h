#pragma once

#include <core/json/JsonValue.h>

#include <cstddef>
#include <cstdint>

struct DataFieldSchema;

// What a verb made to an array came to; a refused verb changes nothing.
enum class [[nodiscard]] DataArrayEditResult : std::uint8_t
{
    Applied,
    // The array holds as many elements as its schema allows.
    Full,
    // No element at the index, or no place for a move to take it.
    OutOfRange,
};

// The verbs every array of a data document offers its elements, made to the array's
// value as its schema `field` lays it out.

// Whether `field` may hold one element more than `count`.
[[nodiscard]] bool DataArrayHasRoom(const DataFieldSchema& field, std::size_t count);
// At `at`, or last when `at` is past the end; a value that is not an array becomes one.
DataArrayEditResult InsertDataArrayElement(JsonValue& array, const DataFieldSchema& field, std::size_t at,
                                           JsonValue element);
// As above, never refused: into an array no schema limits, or one whose owner holds its limit.
void InsertDataArrayElement(JsonValue& array, std::size_t at, JsonValue element);
// A copy just after it, every stable key in it minted afresh.
DataArrayEditResult DuplicateDataArrayElement(JsonValue& array, const DataFieldSchema& field, std::size_t index);
DataArrayEditResult DeleteDataArrayElement(JsonValue& array, std::size_t index);
// Moved `places` earlier (negative) or later; refused past either end.
DataArrayEditResult MoveDataArrayElement(JsonValue& array, std::size_t index, int places);
