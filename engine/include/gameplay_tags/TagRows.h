#pragma once

#include <gameplay_tags/GameplayTagId.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>

class GameplayTagRegistry;

// Rows of data that each say something for a tag and all those under it, or for every tag when they name none. The first
// that answers to a tag counts.
[[nodiscard]] bool TagRowAnswers(const GameplayTagRegistry& tags, GameplayTagId row, GameplayTagId tag);

// The id for TagRowAnswers. Absent when nobody declared the tag.
[[nodiscard]] std::optional<GameplayTagId> FindTagOfRow(const GameplayTagRegistry& tags, std::string_view name);

// Why a row for `tag` below rows for `above` could never count; empty when it can. Needs no registry.
[[nodiscard]] std::string WhyTagRowNeverCounts(std::span<const std::string_view> above, std::string_view tag);
