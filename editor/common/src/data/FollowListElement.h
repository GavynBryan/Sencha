#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Not empty, and no other's in the list.
[[nodiscard]] bool NamesOnlyOne(std::span<const std::string> names, std::string_view name);

// Where the element at `index` of a list whose elements were named `were` is, once they are named `are`: by its name
// where that tells it in both, and else where it was, in a list as long as before, under a name that was not in it. None
// once it is gone.
[[nodiscard]] std::optional<std::size_t> FollowListElement(std::span<const std::string> were,
                                                           std::span<const std::string> are, std::size_t index);
