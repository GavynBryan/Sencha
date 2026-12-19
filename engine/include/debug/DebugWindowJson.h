#pragma once

#include <core/json/JsonValue.h>

class DebugWindowSet;

// The layout of every window that has ever been open. Others have nothing to remember.
[[nodiscard]] JsonValue DebugWindowsToJson(const DebugWindowSet& windows);

// Gives the windows named in `json` the layout it says. An entry with something missing
// or out of range is skipped, and a window it does not name stays as it is. False if
// `json` is not a list of debug windows.
[[nodiscard]] bool ReadDebugWindowsJson(const JsonValue& json, DebugWindowSet& windows);
