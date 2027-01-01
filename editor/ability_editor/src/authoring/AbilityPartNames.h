#pragma once

#include <abilities/AbilityDeclaration.h>
#include <core/json/JsonValue.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The parts of an ability that its other parts name by key -- a local, a phase, a parameter, a cost group -- as a
// person picks one of them.

struct AbilityPart
{
    // What it is called, with its key beside it where another in its list is called the same.
    std::string Name;
    std::string Key;
    const JsonValue* Written = nullptr;
};

// Those in `list` of an ability's `data` ("locals", "phases", "parameters", "costs"), in its order.
[[nodiscard]] std::vector<AbilityPart> AbilityPartsIn(const JsonValue& data, std::string_view list);

// What kind of op `op` is, a lease by the member that names it; none for one that says no kind there is.
[[nodiscard]] std::optional<AbilityOpKind> AbilityOpKindOf(const JsonValue& op);

// The type a local is declared with; none for one that says no type there is.
[[nodiscard]] std::optional<AbilityLocalType> AbilityTypeOfLocal(const JsonValue& local);
// The same of the local `key` of an ability's `data`.
[[nodiscard]] std::optional<AbilityLocalType> AbilityTypeOfLocalNamed(const JsonValue& data, std::string_view key);
