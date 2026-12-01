#pragma once

#include "properties/PropertyNode.h"

#include <zone/ContentRiskRecord.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct WorldPartitionManifest;

// Rows the sheets of a dock and of a link share.

[[nodiscard]] PropertyNode ZoneChoiceRow(std::string key, std::string label, const WorldPartitionManifest& manifest,
                                         ZoneId current);

// Which ways a traveller may pass, keyed "directions".
[[nodiscard]] PropertyNode DirectionsRow(std::uint32_t directions);
[[nodiscard]] std::optional<std::uint32_t> ParseDirections(std::string_view value);

// The world's validation records about one dock or link, each a note, or one
// note reading `valid` when there are none.
void AppendValidationNotes(std::vector<PropertyNode>& rows, std::span<const ContentRiskRecord> records,
                           ContentRiskSourceKind kind, std::uint64_t source, std::string_view valid);
