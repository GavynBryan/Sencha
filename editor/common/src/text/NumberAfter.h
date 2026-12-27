#pragma once

#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>
#include <system_error>

// The number a key ends in, after `prefix`: 12 of "lane:12". None for a key that is not of that shape.
[[nodiscard]] inline std::optional<std::uint64_t> NumberAfter(std::string_view key, std::string_view prefix)
{
    std::uint64_t number = 0;
    if (!key.starts_with(prefix))
        return std::nullopt;
    const char* const end = key.data() + key.size();
    const auto [stopped, failure] = std::from_chars(key.data() + prefix.size(), end, number);
    return failure == std::errc{} && stopped == end ? std::optional(number) : std::nullopt;
}
