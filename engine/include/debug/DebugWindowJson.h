#pragma once

#include <core/json/JsonValue.h>

class DebugWindowSet;

// The layout of every window that has a rectangle, which is every one ever opened.
[[nodiscard]] JsonValue DebugWindowsToJson(const DebugWindowSet& windows);

// Gives the windows named in `json` the layout it says. An entry with a value missing, of
// the wrong type, out of range or of no size is skipped, and a window it does not name
// stays as it is. False if `json` is not a list of debug windows.
[[nodiscard]] bool ReadDebugWindowsJson(const JsonValue& json, DebugWindowSet& windows);
