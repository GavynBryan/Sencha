#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Not empty, and no other's in the list.
[[nodiscard]] bool NamesOnlyOne(std::span<const std::string> names, std::string_view name);
// Whether a path can tell the element at `index` by its name, which also takes one without a path's own signs in it.
[[nodiscard]] bool IsToldByName(std::span<const std::string> names, std::size_t index);

// Where the element at `index` of a list whose elements were named `were` is, once they are named `are`: by its name
// where that tells it in both, and else where it was, in a list as long as before, under a name that was not in it. None
// once it is gone.
[[nodiscard]] std::optional<std::size_t> FollowListElement(std::span<const std::string> were,
                                                           std::span<const std::string> are, std::size_t index);
