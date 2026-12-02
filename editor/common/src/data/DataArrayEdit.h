#pragma once

#include <core/json/JsonValue.h>

#include <cstddef>

struct DataFieldSchema;

// The verbs every array of a data document offers its elements, made to the array's
// value as its schema `field` lays it out; a refused verb changes nothing.

// Whether `field` may hold one element more than `count`.
[[nodiscard]] bool DataArrayHasRoom(const DataFieldSchema& field, std::size_t count);
// At `at`, or last when `at` is past the end; a value that is not an array becomes one.
bool InsertDataArrayElement(JsonValue& array, const DataFieldSchema& field, std::size_t at, JsonValue element);
// A copy just after it, every stable key in it minted afresh.
bool DuplicateDataArrayElement(JsonValue& array, const DataFieldSchema& field, std::size_t index);
bool DeleteDataArrayElement(JsonValue& array, std::size_t index);
// Moved `places` earlier (negative) or later; refused past either end.
bool MoveDataArrayElement(JsonValue& array, std::size_t index, int places);
