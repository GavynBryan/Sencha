#pragma once

#include <core/json/JsonValue.h>

#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

// A JSON number is a double, which holds every whole number up to this one and not every one past it.
inline constexpr std::int64_t kMostWholeInJson = std::int64_t{ 1 } << 53;

// The whole number `value` is; nothing when it is none, or none that a `Whole` holds.
template<std::integral Whole>
[[nodiscard]] std::optional<Whole> JsonWholeNumber(const JsonValue& value)
{
    constexpr bool kNarrow = std::cmp_less(std::numeric_limits<Whole>::max(), kMostWholeInJson);
    constexpr double kMost = static_cast<double>(kNarrow ? static_cast<std::int64_t>(std::numeric_limits<Whole>::max())
                                                         : kMostWholeInJson);
    constexpr double kLeast = !std::is_signed_v<Whole> ? 0.0 : kNarrow ? -kMost - 1.0 : -kMost;
    if (!value.IsNumber() || !(value.AsNumber() >= kLeast && value.AsNumber() <= kMost)
        || value.AsNumber() != std::trunc(value.AsNumber()))
        return std::nullopt;
    return static_cast<Whole>(value.AsNumber());
}
