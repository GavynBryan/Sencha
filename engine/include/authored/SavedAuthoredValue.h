#pragma once

#include <authored/AuthoredValue.h>
#include <core/json/JsonValue.h>

#include <optional>

class World;

// An authored value as a save holds it: its kind and what it is, so it reads back without whatever
// declared it. A tag goes by name and an entity by identity; one that has none is written as nobody.
[[nodiscard]] JsonValue SavedFormOfValue(const AuthoredValue& value, const World& world);
// Nothing when it does not read. A tag that is no longer declared reads as no value.
[[nodiscard]] std::optional<AuthoredValue> ValueFromSavedForm(const JsonValue& saved, const World& world);
