#pragma once

#include <authored/AuthoredValue.h>
#include <core/metadata/DataSchema.h>

#include <array>
#include <cstdint>
#include <string_view>

enum class AuthoredCompare : std::uint8_t
{
    AtLeast,
    AtMost,
    Above,
    Below,
    Equals,
    NotEquals,
};

struct AuthoredCompareName
{
    std::string_view Name;
    AuthoredCompare Value = AuthoredCompare::AtLeast;
};

// How content spells each one.
inline constexpr std::array<AuthoredCompareName, 6> kAuthoredCompareNames{ {
    { "at_least", AuthoredCompare::AtLeast },
    { "at_most", AuthoredCompare::AtMost },
    { "above", AuthoredCompare::Above },
    { "below", AuthoredCompare::Below },
    { "equals", AuthoredCompare::Equals },
    { "not_equals", AuthoredCompare::NotEquals },
} };

// Numbers compare as doubles, true and false as 1 and 0. Anything else is only equal or not, and values
// of different kinds compare false either way.
[[nodiscard]] bool AuthoredComparisonHolds(const AuthoredValue& left, AuthoredCompare compare,
                                           const AuthoredValue& right);

// Why values of these kinds cannot be compared so; empty when they can.
[[nodiscard]] std::string_view AuthoredComparisonRefusal(const DataFieldSchema& left, AuthoredCompare compare,
                                                         const DataFieldSchema& right);

// What a constant compared with a `left` is compiled as: any number for a number, else a `left`.
[[nodiscard]] DataFieldSchema AuthoredComparandOf(const DataFieldSchema& left);
